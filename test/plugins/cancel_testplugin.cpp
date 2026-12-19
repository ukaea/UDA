#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include <atomic>
#include <cstdio>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#  include <arpa/inet.h>
#  include <fcntl.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <signal.h>
#  include <sys/wait.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

#include <c++/UDA.hpp>
#include <client/accAPI.h>
#include <client/connection.h>
#ifdef UDA_CANCEL_HOOK_TESTS
#  include <client/cancelInternal.h>
#endif
#include <client/udaClient.h>
#include <client/udaGetAPI.h>
#include <client/udaPutAPI.h>

// Integration tests for udaCancelAPI(): these need a running per-connection
// (xinetd or systemd Accept=yes) server with TESTPLUGIN, as the other plugin tests do.

namespace {

using Clock = std::chrono::steady_clock;

int get_scalar(const char* signal = "TESTPLUGIN::scalartest()")
{
    int handle = idamGetAPI(signal, "");
    if (handle < 0) {
        return handle;
    }
    int value = getIdamErrorCode(handle) == 0 ? *reinterpret_cast<int*>(getIdamData(handle)) : -1;
    udaFree(handle);
    return value;
}

// Keep calling udaCancelAPI() until it initiates an abort (the request thread may
// still be connecting) or the request has finished.
int cancel_when_connected(const std::atomic<bool>& done)
{
    while (!done) {
        int rc = udaCancelAPI();
        if (rc != 0) {
            return rc;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return 0;
}

#ifndef _WIN32

volatile sig_atomic_t app_sigint_count = 0;

void app_sigint(int)
{
    app_sigint_count = app_sigint_count + 1;
}

// Installs an application SIGINT disposition for one test and restores the old one.
struct SigintDisposition
{
    struct sigaction saved = {};

    explicit SigintDisposition(void (*handler)(int))
    {
        app_sigint_count = 0;
        struct sigaction action = {};
        action.sa_handler = handler;
        sigemptyset(&action.sa_mask);
        sigaction(SIGINT, &action, &saved);
    }

    ~SigintDisposition() { sigaction(SIGINT, &saved, nullptr); }
};

struct InterruptCancelSetting
{
    int saved;
    explicit InterruptCancelSetting(bool enable) : saved(udaSetInterruptCancel(enable ? 1 : 0)) {}
    ~InterruptCancelSetting() { udaSetInterruptCancel(saved); }
};

void (*current_sigint_handler())(int)
{
    struct sigaction current = {};
    sigaction(SIGINT, nullptr, &current);
    return current.sa_handler;
}

// Run `signal` on a request thread and, after 500 ms, send SIGINT to the process:
// every 200 ms until the request returns, or only once if `repeat` is false.
// `thread_setting` is passed to udaSetThreadInterruptCancel() on the request thread.
int get_while_interrupting(const char* signal, bool repeat, Clock::duration* elapsed, int thread_setting = -1)
{
    std::atomic<bool> done{false};
    int value = 0;
    auto start = Clock::now();

    std::thread request([&]() {
        udaSetThreadInterruptCancel(thread_setting);
        value = get_scalar(signal);
        done = true;
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    do {
        kill(getpid(), SIGINT);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    } while (repeat && !done && Clock::now() - start < std::chrono::seconds(20));

    request.join();
    *elapsed = Clock::now() - start;
    return value;
}

#endif // !_WIN32

#ifndef _WIN32

// Holds one descriptor number (the closed session's), so that the next socket the client opens cannot
// reuse it. (A reused number hides stale per-thread socket state, which is why the plain reconnect tests
// above do not catch it.)
struct HeldDescriptor
{
    int fd = -1;

    explicit HeldDescriptor(int number)
    {
        int spare = open("/dev/null", O_RDONLY);
        if (spare >= 0 && dup2(spare, number) == number) {
            fd = number;
        }
        if (spare >= 0 && spare != number) {
            close(spare);
        }
    }

    ~HeldDescriptor()
    {
        if (fd >= 0) {
            close(fd);
        }
    }
};

// After a session was closed and its descriptor number cannot be reused, every thread must still
// be able to get data: a new thread, one that already used the old session, and the main thread.
void require_every_thread_recovers()
{
    int from_new_thread = 0;
    std::thread t2([&]() { from_new_thread = get_scalar(); });
    t2.join();
    REQUIRE( from_new_thread == 10 );

    REQUIRE( get_scalar() == 10 );
    REQUIRE( get_scalar() == 10 );

    int from_another_thread = 0;
    std::thread t3([&]() { from_another_thread = get_scalar(); });
    t3.join();
    REQUIRE( from_another_thread == 10 );
}

#endif // !_WIN32

} // namespace

#ifdef FATCLIENT

TEST_CASE( "Cancel is unsupported by the fat client", "[plugins][TESTPLUGIN][cancel]" )
{
    REQUIRE( udaCancelAPI() == -1 );
    REQUIRE( udaSetInterruptCancel(1) == -1 );
    REQUIRE( udaSetThreadInterruptCancel(1) == -1 );
}

#else

TEST_CASE( "Cancel with no connection does nothing", "[plugins][TESTPLUGIN][cancel]" )
{
#include "setup.inc"

    closeAllConnections();
    REQUIRE( udaCancelAPI() == 0 );
}

TEST_CASE( "Cancel a blocked request, then reconnect", "[plugins][TESTPLUGIN][cancel]" )
{
#include "setup.inc"

    std::atomic<bool> done{false};
    int handle = 0;
    int error_code = 0;
    auto start = Clock::now();

    std::thread request([&]() {
        handle = idamGetAPI("TESTPLUGIN::sleeptest(seconds=30)", "");
        error_code = getIdamErrorCode(handle); // error state is per request thread
        done = true;
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    int rc = cancel_when_connected(done);

    // A second cancel while the first is pending is a no-op.
    int repeat = udaCancelAPI();

    request.join();
    auto elapsed = Clock::now() - start;

    REQUIRE( rc == 1 );
    REQUIRE( repeat == 0 );
    REQUIRE( handle == UDA_REQUEST_CANCELLED );
    REQUIRE( error_code == UDA_REQUEST_CANCELLED );
    REQUIRE( elapsed < std::chrono::seconds(10) );

    // The aborted session is closed and the next request opens a new one.
    REQUIRE( get_scalar() == 10 );
}

#ifndef _WIN32

TEST_CASE( "After a cancel, every thread can get when the next socket has a different number", "[plugins][TESTPLUGIN][cancel][stale]" )
{
#include "setup.inc"

    REQUIRE( get_scalar() == 10 );
    const int first_socket = getIdamServerSocket();
    REQUIRE( first_socket >= 0 );

    std::atomic<bool> done{false};
    int handle = 0;
    std::thread request([&]() {
        handle = idamGetAPI("TESTPLUGIN::sleeptest(seconds=30)", "");
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    REQUIRE( cancel_when_connected(done) == 1 );
    request.join();
    REQUIRE( handle == UDA_REQUEST_CANCELLED );

    HeldDescriptor held(first_socket);
    REQUIRE( held.fd == first_socket );
    require_every_thread_recovers();
    REQUIRE( getIdamServerSocket() != first_socket ); // the new socket really has a different number
}

#endif // !_WIN32

#ifdef UDA_CANCEL_HOOK_TESTS

// These need setGetStartHook(), which is internal to the client library: they are built into a second test executable that
// links the static client library (plugin_test_cancel_hook), and run by test/cancel/run_cancel_tests.sh.
// A cancel that lands just as a get begins, while the session idle from earlier gets is still the one the client holds:
// it returned 1, so that get must end cancelled. The request thread cancels itself at a point of the get (the cancel is
// async-signal-safe and takes no lock), so the ordering that otherwise needs luck is forced.
namespace {

std::atomic<int> hook_stage{0};
std::atomic<int> hook_result{-99};

void cancel_at_stage(int stage)
{
    if (stage == hook_stage.load() && hook_result.load() == -99) {
        hook_result = udaCancelAPI();
    }
}

struct CancelAtStage
{
    explicit CancelAtStage(int stage)
    {
        hook_result = -99;
        hook_stage = stage;
        setGetStartHook(cancel_at_stage);
    }
    ~CancelAtStage() { setGetStartHook(nullptr); }
};

} // namespace

TEST_CASE( "A cancel that lands as a get begins ends that get", "[plugins][TESTPLUGIN][cancel][begin][hook]" )
{
#include "setup.inc"

    REQUIRE( get_scalar() == 10 ); // an idle session
    for (int stage : { 1, 2 }) {
        SECTION( stage == 1 ? "before the get uses the idle session" : "after the get has settled the session it uses" ) {
            // Stage 2 is reached with the session replaced: a timeout of 2 s or less makes the client replace its session
            const int saved_timeout = udaGetProperty("timeout");
            if (stage == 2) {
                udaSetProperty("timeout=2");
            }
            {
                CancelAtStage cancel(stage);
                REQUIRE( idamGetAPI("TESTPLUGIN::scalartest()", "") == UDA_REQUEST_CANCELLED );
                REQUIRE( hook_result == 1 );
            }
            if (stage == 2) {
                std::string restore = "timeout=" + std::to_string(saved_timeout);
                udaSetProperty(restore.c_str());
            }
            // The cancel is spent: the next get is not cancelled
            REQUIRE( get_scalar() == 10 );
            REQUIRE( get_scalar() == 10 );
        }
    }
}

TEST_CASE( "A cancel that lands as a batch begins ends the batch", "[plugins][TESTPLUGIN][cancel][begin][batch][hook]" )
{
#include "setup.inc"

    REQUIRE( get_scalar() == 10 );
    const char* signals[] = { "TESTPLUGIN::scalartest()", "TESTPLUGIN::scalartest()" };
    const char* sources[] = { "", "" };
    int handles[2] = { -1, -1 };
    {
        CancelAtStage cancel(1);
        REQUIRE( idamGetBatchAPI(signals, sources, 2, handles) == UDA_REQUEST_CANCELLED );
        REQUIRE( hook_result == 1 );
    }
    REQUIRE( get_scalar() == 10 );
}

#endif // UDA_CANCEL_HOOK_TESTS

// A cancel with no get in flight returns 0 and leaves nothing behind that cancels the next get
TEST_CASE( "A cancel with no get in flight does not cancel the next get", "[plugins][TESTPLUGIN][cancel][begin]" )
{
#include "setup.inc"

    REQUIRE( get_scalar() == 10 );
    REQUIRE( udaCancelAPI() == 0 );
    REQUIRE( udaCancelAPI() == 0 );
    REQUIRE( get_scalar() == 10 );
    REQUIRE( get_scalar() == 10 );
}

TEST_CASE( "Cancel a batch request", "[plugins][TESTPLUGIN][cancel]" )
{
#include "setup.inc"

    const char* signals[] = { "TESTPLUGIN::scalartest()", "TESTPLUGIN::sleeptest(seconds=30)" };
    const char* sources[] = { "", "" };
    int handles[2] = { -1, -1 };
    std::atomic<bool> done{false};
    int rc = 0;

    std::thread request([&]() {
        rc = idamGetBatchAPI(signals, sources, 2, handles);
        done = true;
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    REQUIRE( cancel_when_connected(done) == 1 );
    request.join();

    REQUIRE( rc == UDA_REQUEST_CANCELLED );
    REQUIRE( get_scalar() == 10 );
}

// A cancel during a batch with an error policy fails the whole call, with either policy: it is never turned into the
// error of a request, however the requests before it fared. The next request opens a new connection.
TEST_CASE( "Cancel a batch request with an error policy", "[plugins][TESTPLUGIN][cancel][batch]" )
{
#include "setup.inc"

    // Collect: a request that failed before the cancel is reported as such, but the cancel is not a request's error.
    // Raise would have stopped at that failure, so there the failing request is after the one that blocks.
    const char* collect_signals[] = { "TESTPLUGIN::scalartest()", "NOSUCHPLUGIN::foo()", "TESTPLUGIN::sleeptest(seconds=30)" };
    const char* raise_signals[] = { "TESTPLUGIN::scalartest()", "TESTPLUGIN::sleeptest(seconds=30)", "NOSUCHPLUGIN::foo()" };
    const char* sources[] = { "", "", "" };

    for (auto policy : { UDA_BATCH_RAISE, UDA_BATCH_COLLECT }) {
        const char** signals = policy == UDA_BATCH_RAISE ? raise_signals : collect_signals;
        SECTION( policy == UDA_BATCH_RAISE ? "raise" : "collect" ) {
            UDA_BATCH_ITEM items[3];
            UDA_BATCH_ERROR failure;
            std::atomic<bool> done{false};
            int rc = 0;
            auto start = Clock::now();

            // The request runs on this thread and the cancel comes from another: a thread's saved socket
            // is restored when its id is reused, and the cancel has closed the session that socket named.
            int cancelled = 0;
            std::thread canceller([&]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                cancelled = cancel_when_connected(done);
            });
            rc = idamGetBatchAPIEx(signals, sources, 3, policy, items, &failure);
            done = true;
            canceller.join();
            CAPTURE( rc, failure.code, failure.index, failure.message );
            REQUIRE( cancelled == 1 );

            REQUIRE( rc == UDA_REQUEST_CANCELLED );
            CHECK( failure.code == UDA_REQUEST_CANCELLED );
            CHECK( failure.index == -1 );
            for (const auto& item : items) {
                CHECK( item.handle == -1 );
            }
            CHECK( Clock::now() - start < std::chrono::seconds(10) );
            REQUIRE( get_scalar() == 10 );
        }
    }
}

TEST_CASE( "C++ wrapper: cancel() makes a batch with a policy throw CancelledException", "[plugins][TESTPLUGIN][cancel][batch]" )
{
#include "setup.inc"

    for (auto policy : { uda::BatchErrorPolicy::Raise, uda::BatchErrorPolicy::Collect }) {
        uda::Client client;
        std::atomic<bool> done{false};
        bool threw = false;
        int cancel_rc = 0;
        std::thread canceller([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            cancel_rc = cancel_when_connected(done);
        });
        try {
            client.get_batch({ "TESTPLUGIN::scalartest()", "TESTPLUGIN::sleeptest(seconds=30)" }, "", policy);
        } catch (const uda::CancelledException&) {
            threw = true;
        }
        done = true;
        canceller.join();
        REQUIRE( cancel_rc == 1 );
        CHECK( threw );
        REQUIRE( get_scalar() == 10 );
    }
}

#ifndef _WIN32

namespace {

bool process_running(const char* pattern)
{
    // The "[s]" idiom stops pgrep's own shell matching the pattern.
    return std::system((std::string("pgrep -f '") + pattern + "' > /dev/null").c_str()) == 0;
}

template <typename Predicate> bool wait_until(Predicate done, int seconds)
{
    auto limit = Clock::now() + std::chrono::seconds(seconds);
    while (Clock::now() < limit) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return done();
}

} // namespace

TEST_CASE( "Aborting a request stops the plugin's child processes", "[plugins][TESTPLUGIN][cancel][children]" )
{
#include "setup.inc"

    std::atomic<bool> done{false};
    std::thread request([&]() {
        idamGetAPI("TESTPLUGIN::sleeptest(seconds=4717, subprocess=1)", "");
        done = true;
    });

    REQUIRE( wait_until([] { return process_running("[s]leep 4717"); }, 10) );   // the child is running
    REQUIRE( cancel_when_connected(done) == 1 );
    request.join();

    REQUIRE( wait_until([] { return !process_running("[s]leep 4717"); }, 5) );   // and was stopped
}

// A client cannot cancel a put, but a stray or forged urgent byte can still arrive: the server must
// finish the put and send its reply (here the abort is signalled directly), and only then exit.
TEST_CASE( "An abort during a put leaves the file intact", "[plugins][TESTPLUGIN][cancel][put]" )
{
#include "setup.inc"

    // Client initialisation is done by the get API: a put needs it to have run once.
    REQUIRE( get_scalar() == 10 );

    const char* dir = std::getenv("UDA_PUT_DIR");
    const std::string path = std::string(dir != nullptr ? dir : "/tmp") + "/uda_puttest_" + std::to_string(getpid());
    const std::string pid_path = path + ".pid";
    std::remove(path.c_str());
    std::remove(pid_path.c_str());

    int put_handle = -1;
    std::thread put([&]() {
        std::string instruction = "TESTPLUGIN::puttest(path=" + path + ", seconds=2)";
        put_handle = idamPutAPI(instruction.c_str(), nullptr);
    });

    long server_pid = 0;
    REQUIRE( wait_until([&] { std::ifstream f(pid_path); return static_cast<bool>(f >> server_pid) && server_pid > 0; }, 10) );
    REQUIRE( kill(static_cast<pid_t>(server_pid), SIGURG) == 0 );
    put.join();
    REQUIRE( put_handle >= 0 );     // the server replied before acting on the abort: the put succeeded

    std::ifstream written(path);
    std::stringstream content;
    content << written.rdbuf();
    REQUIRE( content.str() == "first half\nsecond half\n" );

    // The deferred abort then ends the server.
    REQUIRE( wait_until([&] { return kill(static_cast<pid_t>(server_pid), 0) != 0; }, 5) );
    // The client does not know its server has gone: the next request may fail once (and closes the
    // dead session), but the one after must reconnect cleanly.
    get_scalar();
    REQUIRE( get_scalar() == 10 );

    std::remove(path.c_str());
    std::remove(pid_path.c_str());
}

// A plugin's own thread may be the one that takes the abort signal (the kernel delivers it to any thread that does not
// block it). The server's deferral is on its own thread only, so the handler must hand the signal over to it: a put in
// progress is finished and answered, as when the main thread takes the signal.
TEST_CASE( "An abort taken by a plugin thread during a put leaves the file intact", "[plugins][TESTPLUGIN][cancel][put][thread]" )
{
#include "setup.inc"

    REQUIRE( get_scalar() == 10 );
    // A thread of the plugin, started during a get
    const int worker = idamGetAPI("TESTPLUGIN::workerstart()", "");
    REQUIRE( worker >= 0 );

    const char* dir = std::getenv("UDA_PUT_DIR");
    const std::string path = std::string(dir != nullptr ? dir : "/tmp") + "/uda_putthread_" + std::to_string(getpid());
    const std::string pid_path = path + ".pid";
    std::remove(path.c_str());
    std::remove(pid_path.c_str());

    // The plugin signals its own thread with SIGURG between the two halves of the file
    const std::string instruction = "TESTPLUGIN::puttest(path=" + path + ", seconds=2, killworker=1)";
    const int put_handle = idamPutAPI(instruction.c_str(), nullptr);
    REQUIRE( put_handle >= 0 );     // the server replied before acting on the abort

    std::ifstream written(path);
    std::stringstream content;
    content << written.rdbuf();
    REQUIRE( content.str() == "first half\nsecond half\n" );

    long server_pid = 0;
    REQUIRE( wait_until([&] { std::ifstream f(pid_path); return static_cast<bool>(f >> server_pid) && server_pid > 0; }, 10) );
    // The forwarded abort then ends the server.
    REQUIRE( wait_until([&] { return kill(static_cast<pid_t>(server_pid), 0) != 0; }, 5) );
    get_scalar();
    REQUIRE( get_scalar() == 10 );

    std::remove(path.c_str());
    std::remove(pid_path.c_str());
}

// The abort signal handler returns on a plugin thread (it forwards the signal), so a system call blocked in such a thread
// must be restarted, not fail with EINTR: a thread blocked in read() on a pipe gets SIGURG and still completes.
TEST_CASE( "A plugin thread's blocked read survives the abort signal", "[plugins][TESTPLUGIN][cancel][restart]" )
{
#include "setup.inc"

    REQUIRE( get_scalar() == 10 );
    // As a put, so that the abort is held until the reply (a get is not protected from an abort)
    const int handle = idamPutAPI("TESTPLUGIN::readtest()", nullptr);
    REQUIRE( handle >= 0 );
    // The forwarded abort then ends the server; the client reconnects.
    get_scalar();
    REQUIRE( get_scalar() == 10 );
}

// With UDA_SERVER_SESSION_ABORT=0 (run_cancel_tests.sh --no-abort) the server has no abort handler: a stray urgent
// byte (here signalled directly, during a get) is ignored and the request completes on the same server.
TEST_CASE( "A stray abort is ignored when session abort is off", "[plugins][TESTPLUGIN][noabort]" )
{
#include "setup.inc"

    const char* setting = std::getenv("UDA_SERVER_SESSION_ABORT");
    if (setting == nullptr || std::string(setting) != "0") {
        SUCCEED("needs UDA_SERVER_SESSION_ABORT=0: see run_cancel_tests.sh --no-abort");
        return;
    }
    REQUIRE( get_scalar() == 10 );
    const char* dir = std::getenv("UDA_PUT_DIR");
    const std::string path = std::string(dir != nullptr ? dir : "/tmp") + "/uda_noabort_" + std::to_string(getpid());
    const std::string pid_path = path + ".pid";
    std::remove(pid_path.c_str());

    int handle = -1;
    std::thread request([&]() {
        std::string signal = "TESTPLUGIN::puttest(path=" + path + ", seconds=2)"; // as a get
        handle = idamGetAPI(signal.c_str(), "");
    });
    long server_pid = 0;
    REQUIRE( wait_until([&] { std::ifstream f(pid_path); return static_cast<bool>(f >> server_pid) && server_pid > 0; }, 10) );
    REQUIRE( kill(static_cast<pid_t>(server_pid), SIGURG) == 0 );
    request.join();
    REQUIRE( handle >= 0 );                                   // the request completed
    REQUIRE( kill(static_cast<pid_t>(server_pid), 0) == 0 );   // on a server that is still there
    REQUIRE( get_scalar() == 10 );

    std::remove(path.c_str());
    std::remove(pid_path.c_str());
}

// puttest writes only under the server's UDA_PUT_DIR: a path outside it (directly, through "..", through a symlinked
// directory, or as a symlink in place of the file) is refused and nothing is written.
TEST_CASE( "puttest refuses a path outside UDA_PUT_DIR", "[plugins][TESTPLUGIN][cancel][putdir]" )
{
#include "setup.inc"

    const char* dir = std::getenv("UDA_PUT_DIR");
    if (dir == nullptr) {
        SUCCEED("needs UDA_PUT_DIR (set by run_cancel_tests.sh, for the client and the server)");
        return;
    }
    REQUIRE( get_scalar() == 10 );

    const std::string put_dir = dir;
    const std::string outside = "/tmp/uda_putdir_outside_" + std::to_string(getpid());
    const std::string link_dir = put_dir + "/uda_putdir_link_" + std::to_string(getpid());
    const std::string link_file = put_dir + "/uda_putdir_file_" + std::to_string(getpid());
    std::remove(outside.c_str());
    std::remove(link_dir.c_str());
    std::remove(link_file.c_str());
    REQUIRE( symlink("/tmp", link_dir.c_str()) == 0 );
    REQUIRE( symlink(outside.c_str(), link_file.c_str()) == 0 );
    const std::string base = outside.substr(outside.rfind('/') + 1);

    const auto refused = [&](const std::string& path) {
        const std::string signal = "TESTPLUGIN::puttest(path=" + path + ", seconds=0)";
        return idamGetAPI(signal.c_str(), "") < 0;
    };
    CHECK( refused(outside) );                                 // plainly elsewhere
    CHECK( refused(put_dir + "/../" + base) );                 // ".." out of the directory
    CHECK( refused(link_dir + "/" + base) );                   // a symlinked directory leading out
    CHECK( refused(link_file) );                               // a symlink in place of the file
    CHECK( refused("/etc/uda_putdir_must_not_exist") );
    struct stat st;
    CHECK( stat(outside.c_str(), &st) != 0 );                  // nothing was created

    // Only direct children: not a file in a subdirectory, and not a file with a second hard link
    const std::string sub_dir = put_dir + "/uda_putdir_sub_" + std::to_string(getpid());
    REQUIRE( mkdir(sub_dir.c_str(), 0700) == 0 );
    const std::string in_sub = sub_dir + "/file";
    CHECK( refused(in_sub) );
    CHECK( stat(in_sub.c_str(), &st) != 0 );
    const std::string hard_a = put_dir + "/uda_putdir_hard_a_" + std::to_string(getpid());
    const std::string hard_b = put_dir + "/uda_putdir_hard_b_" + std::to_string(getpid());
    { std::ofstream keep(hard_a); keep << "keep me\n"; }
    REQUIRE( link(hard_a.c_str(), hard_b.c_str()) == 0 );
    CHECK( refused(hard_b) );
    { std::ifstream f(hard_a); std::stringstream c; c << f.rdbuf(); CHECK( c.str() == "keep me\n" ); }   // not truncated
    std::remove(hard_a.c_str());
    std::remove(hard_b.c_str());
    rmdir(sub_dir.c_str());

    // A FIFO without a reader is refused at once (O_NONBLOCK: ENXIO), not waited on for ever
    const std::string fifo = put_dir + "/uda_putdir_fifo_" + std::to_string(getpid());
    REQUIRE( mkfifo(fifo.c_str(), 0600) == 0 );
    const auto started = std::chrono::steady_clock::now();
    CHECK( refused(fifo) );
    CHECK( std::chrono::steady_clock::now() - started < std::chrono::seconds(5) );
    std::remove(fifo.c_str());

    // and a path under it still works
    const std::string inside = put_dir + "/uda_putdir_inside_" + std::to_string(getpid());
    const std::string signal = "TESTPLUGIN::puttest(path=" + inside + ", seconds=0)";
    CHECK( idamGetAPI(signal.c_str(), "") >= 0 );
    CHECK( stat(inside.c_str(), &st) == 0 );

    std::remove(link_dir.c_str());
    std::remove(link_file.c_str());
    std::remove(inside.c_str());
    std::remove((inside + ".pid").c_str());
    std::remove(outside.c_str());
}

// A server without UDA_PUT_DIR refuses puttest altogether (run_cancel_tests.sh --no-put-dir starts such servers).
TEST_CASE( "puttest is refused when the server has no UDA_PUT_DIR", "[plugins][TESTPLUGIN][putdir-unset]" )
{
#include "setup.inc"

    const char* unset = std::getenv("UDA_PUT_DIR_UNSET_ON_SERVER");
    const char* dir = std::getenv("UDA_PUT_DIR");
    if (unset == nullptr || std::string(unset) != "1" || dir == nullptr) {
        SUCCEED("needs servers without UDA_PUT_DIR: see run_cancel_tests.sh --no-put-dir");
        return;
    }
    REQUIRE( get_scalar() == 10 );
    const std::string path = std::string(dir) + "/uda_putdir_unset_" + std::to_string(getpid());
    std::remove(path.c_str());
    const std::string signal = "TESTPLUGIN::puttest(path=" + path + ", seconds=0)";
    CHECK( idamGetAPI(signal.c_str(), "") < 0 );
    struct stat st;
    CHECK( stat(path.c_str(), &st) != 0 );
    CHECK( stat((path + ".pid").c_str(), &st) != 0 );
}

// The server exits in the middle of a get (here: a stray abort, signalled directly). The failed get
// closes the dead session, and later gets, on this and other threads, reconnect cleanly.
TEST_CASE( "A get whose server exits mid-request leaves the client usable", "[plugins][TESTPLUGIN][cancel][children]" )
{
#include "setup.inc"

    REQUIRE( get_scalar() == 10 );
    const char* dir = std::getenv("UDA_PUT_DIR");
    const std::string path = std::string(dir != nullptr ? dir : "/tmp") + "/uda_gettest_" + std::to_string(getpid());
    const std::string pid_path = path + ".pid";
    std::remove(pid_path.c_str());

    int handle = 0;
    std::thread request([&]() {
        std::string signal = "TESTPLUGIN::puttest(path=" + path + ", seconds=3)"; // as a get
        handle = idamGetAPI(signal.c_str(), "");
    });
    long server_pid = 0;
    REQUIRE( wait_until([&] { std::ifstream f(pid_path); return static_cast<bool>(f >> server_pid) && server_pid > 0; }, 10) );
    REQUIRE( kill(static_cast<pid_t>(server_pid), SIGURG) == 0 );
    request.join();
    REQUIRE( handle < 0 );

    REQUIRE( get_scalar() == 10 );
    int other = 0;
    std::thread another([&]() { other = get_scalar(); });
    another.join();
    REQUIRE( other == 10 );

    std::remove(path.c_str());
    std::remove(pid_path.c_str());
}

TEST_CASE( "A thread whose first call could not connect does not break the other threads", "[plugins][TESTPLUGIN][cancel][stale]" )
{
#include "setup.inc"

    const char* port_env = std::getenv("UDA_PORT");
    REQUIRE( port_env != nullptr );
    const int good_port = std::atoi(port_env);

    // A port that was just free, so connecting is refused at once (run_cancel_tests.sh sets
    // UDA_MAX_SOCKET_DELAY=0, so the client does not sleep between its attempts either).
    int refused_port = 0;
    {
        int probe = socket(AF_INET, SOCK_STREAM, 0);
        REQUIRE( probe >= 0 );
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        REQUIRE( bind(probe, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 );
        socklen_t length = sizeof(address);
        REQUIRE( getsockname(probe, reinterpret_cast<sockaddr*>(&address), &length) == 0 );
        refused_port = ntohs(address.sin_port);
        close(probe);
    }

    std::atomic<int> step{0};
    int first = 0;
    int second = 0;
    int third = 0;
    std::thread worker([&]() {
        putIdamServerPort(refused_port);    // nothing listens here: this thread never connects
        first = get_scalar();
        step = 1;
        while (step != 2) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        second = get_scalar();
        third = get_scalar();
    });
    while (step != 1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    putIdamServerPort(good_port);
    const int main_first = get_scalar();
    step = 2;
    worker.join();

    REQUIRE( first != 10 );
    REQUIRE( main_first == 10 );
    REQUIRE( second == 10 );
    REQUIRE( third == 10 );
    REQUIRE( get_scalar() == 10 );
}

TEST_CASE( "After a server exits mid-request, every thread can get when the next socket has a different number", "[plugins][TESTPLUGIN][cancel][children][stale]" )
{
#include "setup.inc"

    REQUIRE( get_scalar() == 10 );
    const int first_socket = getIdamServerSocket();
    REQUIRE( first_socket >= 0 );

    const char* dir = std::getenv("UDA_PUT_DIR");
    const std::string path = std::string(dir != nullptr ? dir : "/tmp") + "/uda_stale_" + std::to_string(getpid());
    const std::string pid_path = path + ".pid";
    std::remove(pid_path.c_str());

    int handle = 0;
    std::thread request([&]() {
        std::string signal = "TESTPLUGIN::puttest(path=" + path + ", seconds=3)"; // as a get
        handle = idamGetAPI(signal.c_str(), "");
    });
    long server_pid = 0;
    REQUIRE( wait_until([&] { std::ifstream f(pid_path); return static_cast<bool>(f >> server_pid) && server_pid > 0; }, 10) );
    REQUIRE( kill(static_cast<pid_t>(server_pid), SIGURG) == 0 );
    request.join();
    REQUIRE( handle < 0 );

    HeldDescriptor held(first_socket);
    REQUIRE( held.fd == first_socket );
    require_every_thread_recovers();
    REQUIRE( getIdamServerSocket() != first_socket ); // the new socket really has a different number

    std::remove(path.c_str());
    std::remove(pid_path.c_str());
}

#endif // !_WIN32

TEST_CASE( "A get straight after a cancelled get succeeds, and servers do not accumulate", "[plugins][TESTPLUGIN][cancel]" )
{
#include "setup.inc"

    // Count only the servers started by this run's inetd shim (its children); skip if not under the runner.
    const char* shim = std::getenv("UDA_SHIM_PID");
    auto servers = [shim] {
        if (shim == nullptr) return 0;
        FILE* p = popen((std::string("pgrep -P ") + shim + " | wc -l").c_str(), "r");
        int n = -1;
        if (p != nullptr) { if (fscanf(p, "%d", &n) != 1) n = -1; pclose(p); }
        return n;
    };
    REQUIRE( get_scalar() == 10 );
    const int baseline = servers();   // includes this session's server (and any unrelated ones)

    for (int cycle = 0; cycle < 5; ++cycle) {
        std::atomic<bool> done{false};
        int handle = 0;
        std::thread request([&]() {
            handle = idamGetAPI("TESTPLUGIN::sleeptest(seconds=30)", "");
            done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        REQUIRE( cancel_when_connected(done) == 1 );
        request.join();
        REQUIRE( handle == UDA_REQUEST_CANCELLED );

        // No -22 ("No Data waiting at Socket"): the aborted session was closed, so this reconnects.
        REQUIRE( get_scalar() == 10 );
    }
    REQUIRE( get_scalar() == 10 );

    // Each cycle's aborted server has exited: no more of the shim's servers than before the cycles.
    REQUIRE( wait_until([&] { return servers() <= baseline; }, 5) );
}

TEST_CASE( "Cancel while idle does nothing", "[plugins][TESTPLUGIN][cancel]" )
{
#include "setup.inc"

    // Cancellation only applies while a get is in progress: an idle session (or a put) is left alone.
    REQUIRE( get_scalar() == 10 );
    REQUIRE( udaCancelAPI() == 0 );
    REQUIRE( get_scalar() == 10 );
}

TEST_CASE( "Cancel racing with requests and reconnects", "[plugins][TESTPLUGIN][cancel]" )
{
#include "setup.inc"

    // Run under ThreadSanitizer: this is what exercises the descriptor-reuse guard.
    // Every abort costs a new server process, so keep the reconnect rate (about 20/s)
    // under the defaults of xinetd (cps = 50 per second) and systemd
    // (MaxConnectionsPerSource=30): exceeding them makes the server refuse connections.
    std::atomic<bool> done{false};
    std::atomic<int> ok{0};
    std::atomic<int> cancelled{0};
    std::atomic<int> unexpected{0};

    // The race is not timing dependent: the canceller only fires after the requester has had a
    // success since its previous cancel (then once more, see below), and the requester keeps going until it has seen both
    // successes and cancellations (at least 3 s, at most 60 s). So a slow machine (TLS connect plus
    // server start taking longer than the cancel interval) lengthens the test instead of failing it.
    const auto race_start = Clock::now();
    std::thread requests([&]() {
        const auto start = race_start;
        for (;;) {
            const auto elapsed = Clock::now() - start;
            if (elapsed >= std::chrono::seconds(60) ||
                (elapsed >= std::chrono::seconds(3) && ok >= 3 && cancelled >= 1)) {
                break;
            }
            int value = get_scalar();
            if (value == 10) {
                ++ok;
            } else if (value == UDA_REQUEST_CANCELLED) {
                ++cancelled;
            } else {
                ++unexpected;
            }
        }
        done = true;
    });

    // A second cancel, shortly after the first, is aimed at the window in which the aborted session is
    // closed and the next request reconnects: that is the interleaving the descriptor-reuse guard in
    // the client exists for. It counts as landing during a reconnect when the first cancel took effect,
    // the requester had already seen it (so it is past the abort), and the second cancel still found a
    // session to abort (the new connection). At most two cancels per success, so progress is guaranteed.
    std::atomic<int> reconnect_cancels{0};
    std::thread canceller([&]() {
        std::mt19937 random{12345};
        std::uniform_int_distribution<int> delay_ms{0, 20};
        int seen = 0;
        while (!done) {
            if (ok <= seen) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            seen = ok;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            const int before = cancelled;
            const int first = udaCancelAPI();
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms(random)));
            const bool abort_seen = first == 1 && cancelled > before;
            if (udaCancelAPI() == 1 && abort_seen) {
                ++reconnect_cancels;
            }
        }
    });

    requests.join();
    canceller.join();

    // Always reported, so that a run that passes on a slow machine can be compared with one that fails.
    std::fprintf(stderr, "RACE ok=%d cancelled=%d unexpected=%d reconnect_cancels=%d seconds=%.2f\n", ok.load(),
                 cancelled.load(), unexpected.load(), reconnect_cancels.load(),
                 std::chrono::duration<double>(Clock::now() - race_start).count());

    REQUIRE( unexpected == 0 );
    REQUIRE( ok > 0 );
    REQUIRE( cancelled > 0 );
    REQUIRE( get_scalar() == 10 );
    REQUIRE( get_scalar() == 10 );
}

TEST_CASE( "C++ wrapper: cancel() makes get() throw CancelledException", "[plugins][TESTPLUGIN][cancel]" )
{
#include "setup.inc"

    std::atomic<bool> done{false};
    bool threw_cancelled = false;

    std::thread request([&]() {
        uda::Client client;
        try {
            client.get("TESTPLUGIN::sleeptest(seconds=30)", "");
        } catch (const uda::CancelledException&) {
            threw_cancelled = true;
        } catch (const uda::UDAException&) {
        }
        done = true;
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    while (!done && !uda::Client::cancel()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    request.join();

    REQUIRE( threw_cancelled );
}

#ifndef _WIN32

TEST_CASE( "Ctrl-C aborts a blocked request when enabled", "[plugins][TESTPLUGIN][cancel][interrupt]" )
{
#include "setup.inc"

    SigintDisposition application(app_sigint);
    InterruptCancelSetting enabled(true);

    Clock::duration elapsed{};
    int value = get_while_interrupting("TESTPLUGIN::sleeptest(seconds=30)", true, &elapsed);

    REQUIRE( value == UDA_REQUEST_CANCELLED );
    REQUIRE( elapsed < std::chrono::seconds(10) );
    REQUIRE( app_sigint_count >= 1 );                   // the application still sees the interrupt
    REQUIRE( current_sigint_handler() == app_sigint );  // and gets its handler back

    REQUIRE( get_scalar() == 10 );
    REQUIRE( current_sigint_handler() == app_sigint );
}

TEST_CASE( "Ctrl-C does not abort a request when disabled", "[plugins][TESTPLUGIN][cancel][interrupt]" )
{
#include "setup.inc"

    SigintDisposition application(app_sigint);
    InterruptCancelSetting disabled(false);

    Clock::duration elapsed{};
    REQUIRE( get_while_interrupting("TESTPLUGIN::sleeptest(seconds=2)", false, &elapsed) == 10 );
    REQUIRE( app_sigint_count == 1 );
}

TEST_CASE( "Ctrl-C handling leaves an ignored SIGINT alone", "[plugins][TESTPLUGIN][cancel][interrupt]" )
{
#include "setup.inc"

    SigintDisposition ignored(SIG_IGN);
    InterruptCancelSetting enabled(true);

    Clock::duration elapsed{};
    REQUIRE( get_while_interrupting("TESTPLUGIN::sleeptest(seconds=2)", false, &elapsed) == 10 );
    REQUIRE( current_sigint_handler() == SIG_IGN );
}

TEST_CASE( "Ctrl-C per-thread setting enables a request thread", "[plugins][TESTPLUGIN][cancel][interrupt]" )
{
#include "setup.inc"

    SigintDisposition application(app_sigint);
    InterruptCancelSetting disabled(false);

    Clock::duration elapsed{};
    REQUIRE( get_while_interrupting("TESTPLUGIN::sleeptest(seconds=30)", true, &elapsed, 1) == UDA_REQUEST_CANCELLED );
    REQUIRE( elapsed < std::chrono::seconds(10) );
    REQUIRE( current_sigint_handler() == app_sigint );
}

TEST_CASE( "Ctrl-C per-thread setting exempts a request thread", "[plugins][TESTPLUGIN][cancel][interrupt]" )
{
#include "setup.inc"

    SigintDisposition application(app_sigint);
    InterruptCancelSetting enabled(true);

    Clock::duration elapsed{};
    REQUIRE( get_while_interrupting("TESTPLUGIN::sleeptest(seconds=2)", false, &elapsed, 0) == 10 );
    REQUIRE( app_sigint_count == 1 );
}

TEST_CASE( "After fork, the child cannot abort the parent's request", "[plugins][TESTPLUGIN][cancel][interrupt][fork]" )
{
#include "setup.inc"

    SigintDisposition application(app_sigint);
    InterruptCancelSetting enabled(true);

    std::atomic<bool> done{false};
    int value = 0;
    std::thread request([&]() {
        value = get_scalar("TESTPLUGIN::sleeptest(seconds=3)");
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(500)); // handler installed, request blocked

    pid_t child = fork();
    if (child == 0) {
        // Async-signal-safe calls only: the parent has other threads. No explicit
        // No explicit reset: the library resets itself via pthread_atfork.
        kill(getpid(), SIGINT);                     // must not reach the parent's session
        const bool ok = udaCancelAPI() == 0 && app_sigint_count == 1;
        _exit(ok ? 0 : 1);
    }
    REQUIRE( child > 0 );
    int status = 0;
    waitpid(child, &status, 0);

    request.join();
    REQUIRE( WIFEXITED(status) );
    REQUIRE( WEXITSTATUS(status) == 0 );
    REQUIRE( value == 10 );
    REQUIRE( app_sigint_count == 0 );               // the parent was not interrupted
}

#endif // !_WIN32

#endif // FATCLIENT
