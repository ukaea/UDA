#ifndef UDA_CLIENTSERVER_SESSIONCANCEL_H
#define UDA_CLIENTSERVER_SESSIONCANCEL_H

// Interim "abort session" support for long-running requests.
//
// cancel() may be called from any thread, or from a signal handler, while
// another thread is blocked in a UDA request. It sends one TCP urgent (OOB)
// byte, which makes a legacy (xinetd/systemd Accept=yes) server terminate on
// SIGURG, then shuts the socket down so the blocked request returns
// promptly. Only the request thread closes the socket or destroys XDR streams.
//
// Descriptor lifetime: the request thread must call retract() before it
// close()s the published descriptor. retract() waits for any cancel() that has
// already loaded the descriptor, so a cancel can never act on a descriptor
// number that has been closed and reused. cancel() never blocks or allocates,
// so it remains async-signal-safe.

#include <atomic>

#ifdef _WIN32
#  include <winsock2.h>
#else
#  include <sys/socket.h>
#endif

namespace uda {
namespace client {

enum class CancelResult : int {
    Unsupported = -1, // this build cannot cancel (e.g. FATCLIENT)
    Nothing = 0,      // no connection, or a cancel is already pending
    Sent = 1,         // the abort was initiated; server termination is not confirmed
};

class SessionCanceller
{
public:
    // Request thread: the connected descriptor that cancel() may act on.
    void publish(int fd)
    {
#if !defined(_WIN32) && defined(SO_NOSIGPIPE)
        int on = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
        cancelled_.store(false);
        fd_.store(fd);
    }

    // Request thread: call before closing the published descriptor.
    void retract()
    {
        fd_.store(-1);
        while (in_flight_.load() != 0) {
            // A concurrent cancel() is between loading fd_ and shutdown();
            // it does not block, so this wait is a handful of instructions.
        }
    }

    // Request thread: forget a pending cancellation once the session is gone.
    void reset() { cancelled_.store(false); }

    bool cancelled() const { return cancelled_.load(); }

    // Request thread: a new request is about to become cancellable. Forgets the cancels of earlier requests.
    void begin_request() { sent_.store(false); }

    // Set by a cancel() that returns Sent, cleared when the next get begins, and read only while a get scope is
    // active (which keeps a put from seeing an earlier get's record). Unlike cancelled(), it is not cleared when the
    // session the cancel aborted is closed or replaced, so the request thread can tell that the request it is
    // running was cancelled even if it has since moved to another session.
    bool sent() const { return sent_.load(); }

    // In the child of fork(), which inherits the descriptor but shares the
    // connection with its parent: stop cancel() acting on it. Async-signal-safe;
    // does not wait, since a cancel() in flight at the fork was in another thread.
    void forget_after_fork()
    {
        fd_.store(-1);
        in_flight_.store(0);
        cancelled_.store(false);
        sent_.store(false);
    }

    // Any thread or signal handler.
    CancelResult cancel()
    {
        in_flight_.fetch_add(1);
        CancelResult result = CancelResult::Nothing;
        const int fd = fd_.load();
        if (fd >= 0 && !cancelled_.exchange(true)) {
            // Before the abort, not after: the request thread acts as soon as it sees the session aborted, and
            // retract() waits for this call to return before the session can be closed, so the request thread
            // always finds this set once a cancel has returned Sent.
            sent_.store(true);
            const char command = 'C';
            ::send(fd, &command, 1, MSG_OOB | send_flags());
            // Wake the request thread whether or not the urgent byte was
            // accepted: the local session is abandoned either way.
            ::shutdown(fd, shutdown_both());
            result = CancelResult::Sent;
        }
        in_flight_.fetch_sub(1);
        return result;
    }

private:
    static constexpr int send_flags()
    {
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags |= MSG_NOSIGNAL;
#endif
#ifdef MSG_DONTWAIT
        flags |= MSG_DONTWAIT;
#endif
        return flags;
    }

    static constexpr int shutdown_both()
    {
#ifdef _WIN32
        return SD_BOTH;
#else
        return SHUT_RDWR;
#endif
    }

    std::atomic<int> fd_{-1};
    std::atomic<int> in_flight_{0};
    std::atomic<bool> cancelled_{false};
    std::atomic<bool> sent_{false};
};

} // namespace client
} // namespace uda

#endif // UDA_CLIENTSERVER_SESSIONCANCEL_H
