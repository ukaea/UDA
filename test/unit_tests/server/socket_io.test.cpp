// Socket I/O callbacks of the server (server_read / server_write): short writes, EINTR, idle accounting, wake-ups
// and descriptor numbers above FD_SETSIZE. Written ahead of the fix (uda-8xg.15): each case documents a defect of
// the select()-slice implementation.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cerrno>
#include <poll.h>
#include <pthread.h>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <server/createXDRStream.h>
#include <climits>

#include <clientserver/socketIO.h>
#include <server/handshake_deadline.h>
#include <server/writer.h>
#include <plugins/pluginStructs.h>

extern int serverSocket;

// Link-time stub: only serverParseServerSide (not exercised here) refers to it.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak)) int findPluginRequestByFormat(const char*, const PLUGINLIST*) { return -1; }
#endif

namespace {

using Clock = std::chrono::steady_clock;

long long ms_since(Clock::time_point t0)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
}

struct SocketPair {
    int fd[2] = {-1, -1};
    SocketPair()
    {
        REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, fd) == 0);
    }
    ~SocketPair()
    {
        for (int f : fd) {
            if (f >= 0) close(f);
        }
    }
};

std::atomic<int> g_alarms{0};

void on_alarm(int) { ++g_alarms; }

// Helper threads must not take the SIGALRM storm: it is aimed at the thread under test
void block_alarm()
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGALRM);
    pthread_sigmask(SIG_BLOCK, &set, nullptr);
}

// A SIGALRM every `usec` microseconds, handled without SA_RESTART so that blocking calls return EINTR
struct SignalStorm {
    struct sigaction old_action = {};
    explicit SignalStorm(long usec)
    {
        struct sigaction action = {};
        action.sa_handler = on_alarm;
        sigemptyset(&action.sa_mask);
        sigaction(SIGALRM, &action, &old_action);
        itimerval timer = {};
        timer.it_interval.tv_usec = timer.it_value.tv_usec = static_cast<decltype(timer.it_value.tv_usec)>(usec);
        setitimer(ITIMER_REAL, &timer, nullptr);
    }
    ~SignalStorm()
    {
        itimerval off = {};
        setitimer(ITIMER_REAL, &off, nullptr);
        sigaction(SIGALRM, &old_action, nullptr);
    }
};

struct ServerSocket {
    int old;
    explicit ServerSocket(int fd) : old(serverSocket) { serverSocket = fd; }
    ~ServerSocket() { serverSocket = old; }
};

struct Io {
    int tot_block_time = 0;
    int timeout = 0;
    IoData data;
    explicit Io(int timeout_seconds) : timeout(timeout_seconds)
    {
        data.server_tot_block_time = &tot_block_time;
        data.server_timeout = &timeout;
    }
};

} // namespace

// A write interrupted by a signal after sending part of the buffer must continue from where it stopped, with the
// remaining length. The reader counts what arrives until end of stream.
TEST_CASE("server_write sends exactly the bytes it is given across short writes", "[socket_io][server]")
{
    constexpr size_t N = 3 * 1024 * 1024;
    constexpr size_t PAD = 4 * 1024 * 1024;     // what an over-long write would send after the buffer
    std::vector<char> storage(N + PAD, '\x5a');
    for (size_t i = 0; i < N; ++i) storage[i] = static_cast<char>(i * 31 + (i >> 8));

    SocketPair sp;
    int small = 4096;
    setsockopt(sp.fd[0], SOL_SOCKET, SO_SNDBUF, &small, sizeof small);
    setsockopt(sp.fd[1], SOL_SOCKET, SO_RCVBUF, &small, sizeof small);

    // The reader stops at end-of-stream, or once the writer is done and nothing more arrives, or at a deadline. It does
    // not rely on the end-of-stream alone: on macOS a read() already blocked when the writer shuts the socket down is
    // sometimes never woken (all the data has arrived, shutdown() succeeds, and the read blocks for ever).
    std::vector<char> received;
    std::atomic<bool> writer_done{false};
    bool reader_timed_out = false;    // checked after the join: Catch2 assertions stay out of helper threads
    std::thread reader([&] {
        block_alarm();
        const auto deadline = Clock::now() + std::chrono::seconds(60);
        char buf[8192];
        for (;;) {
            pollfd pfd = {sp.fd[1], POLLIN, 0};
            const bool done = writer_done.load();    // read before poll(): what was sent before this is in the socket
            const int ready = poll(&pfd, 1, 100);
            if (ready < 0 && errno != EINTR) break;
            if (ready <= 0) {
                if (done && ready == 0) break;    // writer finished and the socket is drained
                if (Clock::now() > deadline) { reader_timed_out = true; break; }
                continue;
            }
            const ssize_t n = read(sp.fd[1], buf, sizeof buf);
            if (n <= 0) break;
            received.insert(received.end(), buf, buf + n);
            if (received.size() < N / 2) std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });

    Io io(60);
    int rc;
    int alarms = 0;
    {
        ServerSocket s(sp.fd[0]);
        g_alarms = 0;
        SignalStorm storm(300);    // interrupts the blocked write after it has sent part of the buffer
        rc = server_write(&io.data, storage.data(), static_cast<int>(N));
        alarms = g_alarms;
    }
    const int shut = shutdown(sp.fd[0], SHUT_WR);
    writer_done = true;
    reader.join();

    REQUIRE(shut == 0);
    REQUIRE_FALSE(reader_timed_out);
    REQUIRE(alarms > 10);    // signals arrived during the write; the pre-fix runs (macOS and Linux) show these produce short writes
    REQUIRE(rc >= 0);
    REQUIRE(received.size() == N);
    REQUIRE(std::memcmp(received.data(), storage.data(), N) == 0);
}

// The idle limit is real elapsed time: signals must neither shorten nor lengthen it
TEST_CASE("server_read idle timeout is elapsed time even when signals interrupt the wait", "[socket_io][server]")
{
    SocketPair sp;
    Io io(1);
    char byte;
    ServerSocket s(sp.fd[0]);

    SignalStorm storm(200);
    const auto t0 = Clock::now();
    const int rc = server_read(&io.data, &byte, 1);
    const long long elapsed = ms_since(t0);

    REQUIRE(rc == -1);
    REQUIRE(elapsed >= 950);
    REQUIRE(elapsed <= 1400);
    REQUIRE(io.tot_block_time > 1000);    // strictly past the limit: what the shut-down code tests for
    REQUIRE(udaIdleLimitMs(1) == 1000);
    REQUIRE(udaIdleLimitMs(2000000000) == INT_MAX);    // a client-supplied lifetime cannot overflow
    REQUIRE(udaIdleLimitMs(-5) == 0);
}

TEST_CASE("server_read accounts the time it waited in server_tot_block_time", "[socket_io][server]")
{
    SocketPair sp;
    Io io(10);
    char byte;
    ServerSocket s(sp.fd[0]);

    bool sent = false;    // checked after the join: Catch2 assertions stay out of helper threads
    std::thread sender([&] {
        block_alarm();
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        const char c = 'x';
        sent = write(sp.fd[1], &c, 1) == 1;
    });
    SignalStorm storm(200);
    const auto t0 = Clock::now();
    const int rc = server_read(&io.data, &byte, 1);
    const long long elapsed = ms_since(t0);
    sender.join();

    REQUIRE(sent);
    REQUIRE(rc == 1);
    REQUIRE(elapsed >= 380);
    // total waiting time ~ elapsed (one slice of slack)
    REQUIRE(io.tot_block_time >= elapsed - 50);
    REQUIRE(io.tot_block_time <= elapsed + 50);
}

// The idle limit applies to each wait, not to the whole transfer: the count starts again for every server_read/server_write
// call. A long exchange made of short waits must never trip it.
TEST_CASE("a slow transfer made of waits shorter than the idle limit is never cut off", "[socket_io][server]")
{
    SocketPair sp;
    Io io(1);
    ServerSocket s(sp.fd[0]);

    bool sent_all = true;    // checked after the join: Catch2 assertions stay out of helper threads
    std::thread sender([&] {
        block_alarm();
        for (int i = 0; i < 5; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
            const char c = static_cast<char>('a' + i);
            sent_all = sent_all && write(sp.fd[1], &c, 1) == 1;
        }
    });
    const auto t0 = Clock::now();
    for (int i = 0; i < 5; ++i) {
        char byte = 0;
        REQUIRE(server_read(&io.data, &byte, 1) == 1);
        REQUIRE(byte == 'a' + i);
        REQUIRE(io.tot_block_time <= 800);    // this wait only, not the transfer so far
    }
    sender.join();
    REQUIRE(sent_all);
    REQUIRE(ms_since(t0) >= 2800);              // longer than the 1 s limit: the whole exchange
}

// An idle server blocks in the kernel: no periodic wake-ups
TEST_CASE("server_read does not wake up while idle", "[socket_io][server]")
{
    SocketPair sp;
    Io io(1);
    char byte;
    ServerSocket s(sp.fd[0]);

    rusage before = {};
    getrusage(RUSAGE_SELF, &before);
    std::thread waiter([&] { server_read(&io.data, &byte, 1); });
    waiter.join();
    rusage after = {};
    getrusage(RUSAGE_SELF, &after);

    const long switches = (after.ru_nvcsw - before.ru_nvcsw) + (after.ru_nivcsw - before.ru_nivcsw);
    INFO("context switches during one idle second: " << switches);
    REQUIRE(switches < 50);    // select slices of 1 ms then 10 ms give several hundred
}

// select()/FD_SET cannot represent a descriptor number >= FD_SETSIZE. Run in a child: the old code corrupts memory.
TEST_CASE("server_read and server_write work on a descriptor number above FD_SETSIZE", "[socket_io][server]")
{
    rlimit limit = {};
    getrlimit(RLIMIT_NOFILE, &limit);
    if (limit.rlim_cur < 1600) {
        limit.rlim_cur = limit.rlim_max < 1600 ? limit.rlim_max : 1600;
        setrlimit(RLIMIT_NOFILE, &limit);
    }
    SocketPair sp;
    const int high = 1500;
    if (dup2(sp.fd[0], high) != high) {
        SKIP("cannot create a descriptor above FD_SETSIZE (RLIMIT_NOFILE)");
    }

    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        alarm(15);    // a hang is a failure, not a stuck test run
        Io io(5);
        serverSocket = high;
        const char out[] = "ping";
        char in[8] = {};
        int status = 0;
        if (write(sp.fd[1], out, 4) != 4) _exit(10);
        if (server_read(&io.data, in, sizeof in) != 4 || std::memcmp(in, "ping", 4) != 0) status = 11;
        char reply[] = "pong";
        if (server_write(&io.data, reply, 4) < 0) status = 12;
        char back[8] = {};
        if (read(sp.fd[1], back, 4) != 4 || std::memcmp(back, "pong", 4) != 0) status = 13;
        _exit(status);
    }
    int wstatus = 0;
    waitpid(pid, &wstatus, 0);
    close(high);
    INFO("child wait status " << wstatus);
    REQUIRE(WIFEXITED(wstatus));
    REQUIRE(WEXITSTATUS(wstatus) == 0);
}

namespace {

// A handshake deadline on the socket for one test, ended even when the test fails
struct HandshakeDeadline {
    HandshakeDeadline(int fd, int seconds) { uda::server::startHandshakeDeadline(fd, udaMonotonicMs(), seconds); }
    ~HandshakeDeadline() { uda::server::endHandshakeDeadline(); }
};

} // namespace

// The handshake deadline is one limit for every wait together: neither a peer that always has another byte ready nor one
// that sends slowly extends it
TEST_CASE("server_read is cut off at the handshake deadline however the peer sends", "[socket_io][server][handshake]")
{
    const int interval_ms = GENERATE(0, 100);
    CAPTURE(interval_ms);
    SocketPair sp;
    Io io(60);
    ServerSocket s(sp.fd[0]);

    std::atomic<bool> stop{false};
    const auto t0 = Clock::now();
    HandshakeDeadline deadline(sp.fd[0], 1);
    std::thread sender([&] {
        block_alarm();
        fcntl(sp.fd[1], F_SETFL, O_NONBLOCK);
        const char c = 'x';
        while (!stop) {
            (void)!write(sp.fd[1], &c, 1);
            if (interval_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
        }
    });
    int reads = 0;
    char byte;
    while (ms_since(t0) < 5000 && server_read(&io.data, &byte, 1) == 1) ++reads;
    const long long elapsed = ms_since(t0);
    stop = true;
    sender.join();

    REQUIRE(reads > 3);
    REQUIRE(elapsed >= 950);
    REQUIRE(elapsed <= 1500);
    REQUIRE(uda::server::handshakeDeadlineExpired());
}

TEST_CASE("server_write is cut off at the handshake deadline when the peer does not read", "[socket_io][server][handshake]")
{
    SocketPair sp;
    Io io(60);
    ServerSocket s(sp.fd[0]);
    std::vector<char> data(8 * 1024 * 1024, 'x');    // more than the socket buffers hold

    const auto t0 = Clock::now();
    HandshakeDeadline deadline(sp.fd[0], 1);
    const int rc = server_write(&io.data, data.data(), static_cast<int>(data.size()));
    const long long elapsed = ms_since(t0);

    REQUIRE(rc == -1);
    REQUIRE(elapsed >= 950);
    REQUIRE(elapsed <= 1500);
}

TEST_CASE("the socket and the idle limit are as before once the handshake has ended", "[socket_io][server][handshake]")
{
    SocketPair sp;
    Io io(1);
    ServerSocket s(sp.fd[0]);
    const int flags = fcntl(sp.fd[0], F_GETFL);
    char byte;

    REQUIRE(uda::server::handshakeRemainingMs() == -1);
    uda::server::startHandshakeDeadline(sp.fd[0], udaMonotonicMs() - 1000, 1);    // the time already used counts
    REQUIRE(uda::server::handshakeDeadlineExpired());
    REQUIRE(server_read(&io.data, &byte, 1) == -1);
    uda::server::endHandshakeDeadline();

    REQUIRE_FALSE(uda::server::handshakeDeadlineExpired());
    REQUIRE(uda::server::handshakeRemainingMs() == -1);
    REQUIRE(fcntl(sp.fd[0], F_GETFL) == flags);
    const auto t0 = Clock::now();
    REQUIRE(server_read(&io.data, &byte, 1) == -1);
    REQUIRE(ms_since(t0) >= 950);
    REQUIRE(io.tot_block_time > 1000);
}

// Something that takes no notice of the deadline (here, a sleep) is ended by the backstop, even if the launcher left
// SIGALRM ignored and blocked
TEST_CASE("a process still busy after the handshake deadline is ended", "[socket_io][server][handshake]")
{
    int err[2];
    REQUIRE(pipe(err) == 0);
    const auto t0 = Clock::now();
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        dup2(err[1], STDERR_FILENO);
        signal(SIGALRM, SIG_IGN);
        block_alarm();
        uda::server::startHandshakeDeadline(-1, udaMonotonicMs(), 1);
        while (ms_since(t0) < 10000) usleep(100000);
        _exit(0);
    }
    close(err[1]);
    int wstatus = 0;
    waitpid(pid, &wstatus, 0);
    char message[256] = {};
    const ssize_t length = read(err[0], message, sizeof(message) - 1);
    close(err[0]);

    INFO("child wait status " << wstatus);
    REQUIRE(WIFEXITED(wstatus));
    REQUIRE(WEXITSTATUS(wstatus) == 128 + SIGALRM);
    REQUIRE(ms_since(t0) >= (1 + uda::server::HANDSHAKE_BACKSTOP_SECONDS) * 1000 - 50);
    REQUIRE(length > 0);
    REQUIRE(std::string(message).find("handshake not completed within 1 s") != std::string::npos);
}

TEST_CASE("completing the handshake cancels the backstop and leaves SIGALRM as it was", "[socket_io][server][handshake]")
{
    struct sigaction ours = {}, before = {}, after = {};
    ours.sa_handler = on_alarm;
    sigemptyset(&ours.sa_mask);
    sigaction(SIGALRM, &ours, &before);
    sigset_t mask_before, mask_after;
    pthread_sigmask(SIG_SETMASK, nullptr, &mask_before);
    block_alarm();

    uda::server::startHandshakeDeadline(-1, udaMonotonicMs(), 30);
    uda::server::endHandshakeDeadline();
    const unsigned int left = alarm(0);
    pthread_sigmask(SIG_SETMASK, &mask_before, &mask_after);
    sigaction(SIGALRM, &before, &after);

    REQUIRE(left == 0);
    REQUIRE(after.sa_handler == on_alarm);
    REQUIRE(sigismember(&mask_after, SIGALRM) == 1);
}

namespace {

// Runs body in a child process, which exits with what it returns. Gives up after limit_ms: -1. Otherwise the wait status.
template <typename Body>
int run_in_child(Body body, long long limit_ms)
{
    const auto t0 = Clock::now();
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) _exit(body());
    int wstatus = 0;
    while (waitpid(pid, &wstatus, WNOHANG) == 0) {
        if (ms_since(t0) > limit_ms) {
            kill(pid, SIGKILL);
            waitpid(pid, &wstatus, 0);
            return -1;
        }
        usleep(20000);
    }
    return wstatus;
}

// Until after the backstop of a 1 s deadline would have ended the process
void outlive_backstop()
{
    const auto t0 = Clock::now();
    while (ms_since(t0) < (2 + uda::server::HANDSHAKE_BACKSTOP_SECONDS) * 1000) usleep(50000);
}

} // namespace

// Plugin libraries are opened during the handshake, and code that runs as they load may change SIGALRM
TEST_CASE("a library that changes SIGALRM during the handshake does not leave the backstop running",
          "[socket_io][server][handshake]")
{
    enum { SetsDefault, RestoresOursLater, HasOwnHandler };
    const int library = GENERATE(as<int>{}, SetsDefault, RestoresOursLater, HasOwnHandler);
    CAPTURE(library);

    const int wstatus = run_in_child([library] {
        g_alarms = 0;    // the tests before this one have counted some
        uda::server::startHandshakeDeadline(-1, udaMonotonicMs(), 1);
        const auto ours = signal(SIGALRM, library == SetsDefault ? SIG_DFL : on_alarm);
        uda::server::endHandshakeDeadline();
        if (library == RestoresOursLater) signal(SIGALRM, ours);
        outlive_backstop();
        return g_alarms == 0 ? 0 : 1;
    }, 10000);

    INFO("child wait status " << wstatus);
    REQUIRE(WIFEXITED(wstatus));
    REQUIRE(WEXITSTATUS(wstatus) == 0);
}

TEST_CASE("a timer that a library started during the handshake is kept", "[socket_io][server][handshake]")
{
    const int wstatus = run_in_child([] {
        uda::server::startHandshakeDeadline(-1, udaMonotonicMs(), 1);
        signal(SIGALRM, on_alarm);
        itimerval theirs = {};
        theirs.it_value.tv_sec = 100;
        theirs.it_interval.tv_sec = 7;
        setitimer(ITIMER_REAL, &theirs, nullptr);
        uda::server::endHandshakeDeadline();
        itimerval now = {};
        getitimer(ITIMER_REAL, &now);
        struct sigaction action = {};
        sigaction(SIGALRM, nullptr, &action);
        return now.it_value.tv_sec >= 98 && now.it_interval.tv_sec == 7 && action.sa_handler == on_alarm ? 0 : 1;
    }, 10000);
    REQUIRE(WIFEXITED(wstatus));
    REQUIRE(WEXITSTATUS(wstatus) == 0);
}

TEST_CASE("the backstop is not held up by a standard error that nobody reads", "[socket_io][server][handshake]")
{
    int err[2];
    REQUIRE(pipe(err) == 0);
    fcntl(err[1], F_SETFL, O_NONBLOCK);
    const std::vector<char> filler(4096, 'x');
    while (write(err[1], filler.data(), filler.size()) > 0) {}
    while (write(err[1], filler.data(), 1) > 0) {}
    fcntl(err[1], F_SETFL, 0);

    const int wstatus = run_in_child([&err] {
        dup2(err[1], STDERR_FILENO);
        uda::server::startHandshakeDeadline(-1, udaMonotonicMs(), 1);
        outlive_backstop();
        return 0;
    }, 6000);
    close(err[0]);
    close(err[1]);

    REQUIRE(wstatus != -1);
    REQUIRE(WIFEXITED(wstatus));
    REQUIRE(WEXITSTATUS(wstatus) == 128 + SIGALRM);
}
