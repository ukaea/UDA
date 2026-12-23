#ifndef UDA_AUTHENTICATION_SIGPIPEGUARD_H
#define UDA_AUTHENTICATION_SIGPIPEGUARD_H

// Keeps socket writes from killing the process with SIGPIPE when the peer has
// gone or the connection has been shut down, as udaCancelAPI() does: OpenSSL
// writes to the descriptor itself, and the client's plain writes (clientWriteout,
// uda::client::writeout) are guarded the same way.
//
// Where the socket can be marked SO_NOSIGPIPE (macOS, BSD; done when the
// connection is published for cancellation) this is unnecessary. Elsewhere
// (Linux) SIGPIPE is blocked for the calling thread only, and a SIGPIPE raised
// by the guarded call is discarded before the thread's mask is restored. The
// process-wide SIGPIPE disposition is never changed.

#include <csignal>

#ifndef _WIN32
#  include <sys/socket.h> // SO_NOSIGPIPE, where it exists
#endif

#if !defined(_WIN32) && !defined(SO_NOSIGPIPE)
#  include <cerrno>
#  include <ctime>
#  include <pthread.h>
#  include <signal.h>
#  define UDA_SIGPIPE_GUARD_NEEDED 1
#endif

namespace uda {
namespace authentication {

#ifdef UDA_SIGPIPE_GUARD_NEEDED

class SigpipeGuard
{
public:
    SigpipeGuard()
    {
        sigemptyset(&pipe_);
        sigaddset(&pipe_, SIGPIPE);
        sigset_t pending;
        sigemptyset(&pending);
        sigpending(&pending);
        was_pending_ = sigismember(&pending, SIGPIPE) == 1;
        blocked_ = pthread_sigmask(SIG_BLOCK, &pipe_, &saved_) == 0;
    }

    ~SigpipeGuard()
    {
        if (!blocked_) {
            return;
        }
        const int saved_errno = errno; // callers inspect errno after the guarded call
        if (!was_pending_) {
            sigset_t pending;
            sigemptyset(&pending);
            sigpending(&pending);
            if (sigismember(&pending, SIGPIPE) == 1) {
                const timespec no_wait = {0, 0};
                while (sigtimedwait(&pipe_, nullptr, &no_wait) == -1 && errno == EINTR) {}
            }
        }
        pthread_sigmask(SIG_SETMASK, &saved_, nullptr);
        errno = saved_errno;
    }

    SigpipeGuard(const SigpipeGuard&) = delete;
    SigpipeGuard& operator=(const SigpipeGuard&) = delete;

private:
    sigset_t pipe_ = {};
    sigset_t saved_ = {};
    bool was_pending_ = false;
    bool blocked_ = false;
};

#else

// Nothing to do: user-provided so that guard objects do not warn as unused.
class SigpipeGuard
{
public:
    SigpipeGuard() {}
    ~SigpipeGuard() {}
    SigpipeGuard(const SigpipeGuard&) = delete;
    SigpipeGuard& operator=(const SigpipeGuard&) = delete;
};

#endif

} // namespace authentication
} // namespace uda

#endif // UDA_AUTHENTICATION_SIGPIPEGUARD_H
