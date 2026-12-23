#include "handshake_deadline.h"

#ifndef _WIN32
#  include <fcntl.h>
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
#endif
}

void endHandshakeDeadline()
{
#ifndef _WIN32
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
