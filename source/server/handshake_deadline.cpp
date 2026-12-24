#include "handshake_deadline.h"

#ifndef _WIN32
#  include <algorithm>
#  include <csignal>
#  include <cstdio>
#  include <cstdlib>
#  include <fcntl.h>
#  include <poll.h>
#  include <sys/time.h>
#  include <unistd.h>
#endif

#include <clientserver/socketIO.h>

namespace uda::server {

namespace {

struct Deadline {
    bool active = false;
    long long at_ms = 0;
    int seconds = 0;
    int fd = -1;
    int saved_flags = -1;    // the socket's flags, if they were changed
};

Deadline g_deadline;

#ifndef _WIN32
// The backstop. A handler, rather than the default action, so that it can say why the process ended and so that an
// ignored SIGALRM inherited from the launcher does not disable it. A child process has no alarm, and libcurl, when it is
// built without a threaded resolver and times its lookups with SIGALRM, puts the handler and the alarm back afterwards.
//
// Plugin libraries are opened during the handshake. One that calls alarm() or changes SIGALRM as it loads can disable the
// backstop or set it off early: there is one alarm and one handler per process. The ordinary deadline does not use them.
struct Backstop {
    bool armed = false;
    long long due_ms = 0;
    struct sigaction saved_action = {};
    bool was_blocked = false;
};

Backstop g_backstop;
char g_backstop_message[128];
int g_backstop_message_length = 0;
volatile sig_atomic_t g_handshake_over = 0;

// May run on any thread, in the middle of anything: async-signal-safe calls only
void end_process(int)
{
    if (g_handshake_over) {
        return; // a library that had saved this handler has put it back since
    }
    // Standard error may be a full pipe that nobody reads: do without the message rather than block
    pollfd standard_error = {STDERR_FILENO, POLLOUT, 0};
    if (poll(&standard_error, 1, 0) == 1 && (standard_error.revents & POLLOUT)) {
        const ssize_t ignored = write(STDERR_FILENO, g_backstop_message, g_backstop_message_length);
        (void)ignored;
    }
    _exit(HANDSHAKE_BACKSTOP_EXIT);
}

void arm_backstop()
{
    g_backstop_message_length = snprintf(g_backstop_message, sizeof(g_backstop_message),
                                         "UDA server: ended: handshake not completed within %d s, and still busy\n",
                                         g_deadline.seconds);
    struct sigaction action = {};
    action.sa_handler = end_process;
    action.sa_flags = SA_RESTART; // for when it returns
    sigemptyset(&action.sa_mask);
    g_handshake_over = 0;
    if (sigaction(SIGALRM, &action, &g_backstop.saved_action) != 0) {
        return;
    }
    sigset_t alarm_signal, old_mask;
    sigemptyset(&alarm_signal);
    sigaddset(&alarm_signal, SIGALRM);
    sigemptyset(&old_mask);
    pthread_sigmask(SIG_UNBLOCK, &alarm_signal, &old_mask);
    g_backstop.was_blocked = sigismember(&old_mask, SIGALRM) == 1;
    g_backstop.armed = true;

    const long long now_ms = udaMonotonicMs();
    const long long left_ms = g_deadline.at_ms + HANDSHAKE_BACKSTOP_SECONDS * 1000LL - now_ms;
    const long long seconds = std::max(1LL, (left_ms + 999) / 1000);
    g_backstop.due_ms = now_ms + seconds * 1000;
    alarm(static_cast<unsigned int>(seconds));
}

void disarm_backstop()
{
    if (!g_backstop.armed) {
        return;
    }
    g_handshake_over = 1;

    // Always stop the alarm: left running it could end a healthy session, whoever has the handler by now
    const itimerval off = {};
    itimerval stopped = {};
    setitimer(ITIMER_REAL, &off, &stopped);
    // Unless it is clearly not ours, because it repeats or is due at quite another time: a library started that one, and
    // gets it back. The margin is for libcurl, which puts our alarm back in whole seconds. When in doubt it stays off.
    constexpr long long MARGIN_MS = 3000;
    const long long left_ms = stopped.it_value.tv_sec * 1000LL + stopped.it_value.tv_usec / 1000;
    const bool running = timerisset(&stopped.it_value);
    if (running && (timerisset(&stopped.it_interval) ||
                    std::llabs(left_ms - (g_backstop.due_ms - udaMonotonicMs())) > MARGIN_MS)) {
        setitimer(ITIMER_REAL, &stopped, nullptr);
    }

    // The handler goes back to what it was only if it is still ours: otherwise a library has taken it
    struct sigaction current = {};
    if (sigaction(SIGALRM, nullptr, &current) == 0 && current.sa_handler == end_process) {
        sigaction(SIGALRM, &g_backstop.saved_action, nullptr);
        if (g_backstop.was_blocked) {
            sigset_t alarm_signal;
            sigemptyset(&alarm_signal);
            sigaddset(&alarm_signal, SIGALRM);
            pthread_sigmask(SIG_BLOCK, &alarm_signal, nullptr);
        }
    }
    g_backstop = Backstop{};
}
#endif

} // namespace

void startHandshakeDeadline(int fd, long long start_ms, int seconds)
{
    g_deadline = Deadline{};
    g_deadline.active = true;
    g_deadline.at_ms = start_ms + static_cast<long long>(seconds) * 1000;
    g_deadline.seconds = seconds;
    g_deadline.fd = fd;
#ifndef _WIN32
    const int flags = fcntl(fd, F_GETFL);
    if (flags != -1 && (flags & O_NONBLOCK) == 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) != -1) {
        g_deadline.saved_flags = flags;
    }
    arm_backstop();
#endif
}

void endHandshakeDeadline()
{
#ifndef _WIN32
    disarm_backstop();
    if (g_deadline.saved_flags != -1) {
        fcntl(g_deadline.fd, F_SETFL, g_deadline.saved_flags);
    }
#endif
    g_deadline = Deadline{};
}

bool handshakeDeadlineActive()
{
    return g_deadline.active;
}

long long handshakeRemainingMs()
{
    if (!g_deadline.active) {
        return -1;
    }
    const long long left = g_deadline.at_ms - udaMonotonicMs();
    return left > 0 ? left : 0;
}

bool handshakeDeadlineExpired()
{
    return handshakeRemainingMs() == 0;
}

int handshakeWait(int fd, bool for_write)
{
    if (handshakeDeadlineExpired()) {
        return UDA_WAIT_TIMEOUT;
    }
    const long long left = handshakeRemainingMs();
    return for_write ? udaWaitWritable(fd, left) : udaWaitReadable(fd, left);
}

std::string handshakeTimeoutMessage(const std::string& doing)
{
    return "handshake not completed within " + std::to_string(g_deadline.seconds) + " s (" + doing + ")";
}

} // namespace uda::server
