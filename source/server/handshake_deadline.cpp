#include "handshake_deadline.h"

#ifndef _WIN32
#  include <algorithm>
#  include <csignal>
#  include <cstdio>
#  include <fcntl.h>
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
struct Backstop {
    bool armed = false;
    struct sigaction saved_action = {};
    bool was_blocked = false;
};

Backstop g_backstop;
char g_backstop_message[128];
int g_backstop_message_length = 0;

// May run on any thread, in the middle of anything: async-signal-safe calls only
void end_process(int)
{
    const ssize_t ignored = write(STDERR_FILENO, g_backstop_message, g_backstop_message_length);
    (void)ignored;
    _exit(HANDSHAKE_BACKSTOP_EXIT);
}

void arm_backstop()
{
    g_backstop_message_length = snprintf(g_backstop_message, sizeof(g_backstop_message),
                                         "UDA server: ended: handshake not completed within %d s, and still busy\n",
                                         g_deadline.seconds);
    struct sigaction action = {};
    action.sa_handler = end_process;
    sigemptyset(&action.sa_mask);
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

    const long long left_ms = g_deadline.at_ms + HANDSHAKE_BACKSTOP_SECONDS * 1000LL - udaMonotonicMs();
    alarm(static_cast<unsigned int>(std::max(1LL, (left_ms + 999) / 1000)));
}

void disarm_backstop()
{
    if (!g_backstop.armed) {
        return;
    }
    // A plugin loaded meanwhile may have taken SIGALRM for itself: then the handler and the alarm are its own
    struct sigaction current = {};
    if (sigaction(SIGALRM, nullptr, &current) == 0 && current.sa_handler == end_process) {
        alarm(0);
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
