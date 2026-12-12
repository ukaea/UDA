#include "socketIO.h"

#include <cerrno>
#include <climits>

#ifdef _WIN32
#  include <winsock2.h>
#else
#  include <poll.h>
#  include <time.h>
#  include <unistd.h>
#endif

long long udaMonotonicMs()
{
#ifdef _WIN32
    return static_cast<long long>(GetTickCount64());
#else
    timespec ts = {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<long long>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
#endif
}

long long udaIdleLimitMs(int seconds)
{
    const long long ms = static_cast<long long>(seconds) * 1000;
    return ms < 0 ? 0 : (ms > INT_MAX ? INT_MAX : ms);
}

namespace {

// Milliseconds still to wait for a deadline (< 0: no deadline), as poll() takes them
int remaining_ms(long long deadline)
{
    if (deadline < 0) {
        return -1;
    }
    const long long left = deadline - udaMonotonicMs();
    if (left <= 0) {
        return 0;
    }
    return left > INT_MAX ? INT_MAX : static_cast<int>(left);
}

#ifdef _WIN32

int wait_for(int fd, bool for_write, long long timeout_ms)
{
    const long long deadline = timeout_ms < 0 ? -1 : udaMonotonicMs() + timeout_ms;
    for (;;) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(static_cast<SOCKET>(fd), &set);
        const int left = remaining_ms(deadline);
        timeval tv = {};
        timeval* ptv = nullptr;
        if (left >= 0) {
            tv.tv_sec = left / 1000;
            tv.tv_usec = (left % 1000) * 1000;
            ptv = &tv;
        }
        const int rc = select(fd + 1, for_write ? nullptr : &set, for_write ? &set : nullptr, nullptr, ptv);
        if (rc > 0) {
            return UDA_WAIT_READY;
        }
        if (rc == 0) {
            if (deadline < 0 || remaining_ms(deadline) == 0) {
                return UDA_WAIT_TIMEOUT;
            }
            continue;
        }
        if (WSAGetLastError() == WSAEINTR) {
            continue;
        }
        errno = WSAGetLastError();
        return UDA_WAIT_ERROR;
    }
}

#else

int wait_for(int fd, bool for_write, long long timeout_ms)
{
    const long long deadline = timeout_ms < 0 ? -1 : udaMonotonicMs() + timeout_ms;
    for (;;) {
        pollfd pfd = {};
        pfd.fd = fd;
        pfd.events = for_write ? POLLOUT : POLLIN;
        const int rc = poll(&pfd, 1, remaining_ms(deadline));
        if (rc > 0) {
            // POLLERR, POLLHUP and POLLNVAL also count: the following read() or write() reports the real error
            return UDA_WAIT_READY;
        }
        if (rc == 0) {
            if (deadline < 0 || remaining_ms(deadline) == 0) {
                return UDA_WAIT_TIMEOUT;
            }
            continue;
        }
        if (errno == EINTR) {
            continue;
        }
        return UDA_WAIT_ERROR;
    }
}

#endif

} // namespace

int udaWaitReadable(int fd, long long timeout_ms)
{
    return wait_for(fd, false, timeout_ms);
}

int udaWaitWritable(int fd, long long timeout_ms)
{
    return wait_for(fd, true, timeout_ms);
}

int udaWriteAll(int fd, const char* buf, int count)
{
    int sent = 0;
    while (sent < count) {
#ifdef _WIN32
        const int rc = send(static_cast<SOCKET>(fd), buf + sent, count - sent, 0);
        if (rc == SOCKET_ERROR) {
            const int error = WSAGetLastError();
            if (error == WSAEINTR) {
                continue;
            }
            if (error == WSAEWOULDBLOCK) {
                if (udaWaitWritable(fd, -1) == UDA_WAIT_ERROR) {
                    return -1;
                }
                continue;
            }
            errno = error;
            return -1;
        }
#else
        const ssize_t rc = write(fd, buf + sent, static_cast<size_t>(count - sent));
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (udaWaitWritable(fd, -1) == UDA_WAIT_ERROR) {
                    return -1;
                }
                continue;
            }
            return -1;
        }
#endif
        if (rc == 0) {
            errno = EIO;    // no progress and no error: do not spin
            return -1;
        }
        sent += static_cast<int>(rc);
    }
    return count;
}
