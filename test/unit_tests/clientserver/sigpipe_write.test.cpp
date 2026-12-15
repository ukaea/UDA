// A client write to a peer that has closed the connection must fail with EPIPE without raising SIGPIPE, and must leave
// the application's SIGPIPE handling as it was. Tested for the sequence clientWriteout() (client) runs: SigpipeGuard, then udaWriteAll on a socket that the session canceller has published.
#include <catch2/catch_test_macros.hpp>

#ifndef _WIN32

#include <csignal>
#include <cerrno>

#include <sys/socket.h>
#include <unistd.h>

#include <authentication/sigpipeGuard.h>
#include <clientserver/sessionCancel.h>
#include <clientserver/socketIO.h>
#ifdef UDA_TEST_CLIENT2
#  include <client2/connection.hpp>   // client2 is not built in 2.10: its case is compiled only where it is
#endif

namespace {

volatile sig_atomic_t sigpipes = 0;

void count_sigpipe(int)
{
    ++sigpipes;
}

struct Disposition {
    struct sigaction action = {};
    sigset_t mask = {};
    Disposition()
    {
        sigaction(SIGPIPE, nullptr, &action);
        pthread_sigmask(SIG_BLOCK, nullptr, &mask);
    }
    bool same_as(const Disposition& other) const
    {
        return action.sa_handler == other.action.sa_handler && action.sa_flags == other.action.sa_flags &&
               sigismember(&mask, SIGPIPE) == sigismember(&other.mask, SIGPIPE);
    }
};

// Installs a SIGPIPE disposition for the scope of a test and restores the original one when it ends, so that a failing
// REQUIRE cannot leave a handler behind for later tests.
class ScopedSigpipeAction {
public:
    explicit ScopedSigpipeAction(void (*handler)(int))
    {
        struct sigaction action = {};
        action.sa_handler = handler;
        sigemptyset(&action.sa_mask);
        REQUIRE( sigaction(SIGPIPE, &action, &original_) == 0 );
    }
    ~ScopedSigpipeAction() { sigaction(SIGPIPE, &original_, nullptr); }
    ScopedSigpipeAction(const ScopedSigpipeAction&) = delete;
    ScopedSigpipeAction& operator=(const ScopedSigpipeAction&) = delete;

private:
    struct sigaction original_ = {};
};

// Whether a SIGPIPE is left pending for this thread, to be delivered later (when a guard's block ends)
bool sigpipe_pending()
{
    sigset_t pending;
    sigemptyset(&pending);
    sigpending(&pending);
    return sigismember(&pending, SIGPIPE) == 1;
}

// Write to a socket whose peer has closed, as clientWriteout does
int write_to_closed_peer(int& write_errno)
{
    int fds[2];
    REQUIRE( socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0 );
    uda::client::SessionCanceller canceller;
    canceller.publish(fds[0]);      // sets SO_NOSIGPIPE where the platform has it (macOS), as the client connection does
    close(fds[1]);

    int rc;
    {
        uda::authentication::SigpipeGuard guard;
        errno = 0;
        rc = udaWriteAll(fds[0], "request", 7);
        write_errno = errno;
    }
    canceller.retract();
    close(fds[0]);
    return rc;
}

#ifdef UDA_TEST_CLIENT2
// The real client2 write function, on a socket published as Connection does when it connects
int client2_write_to_closed_peer()
{
    int fds[2];
    REQUIRE( socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0 );
    uda::client::SessionCanceller canceller;
    canceller.publish(fds[0]);
    close(fds[1]);

    int client_socket = fds[0];
    uda::client::IoData io_data{&client_socket};
    char request[] = "request";
    const int result = uda::client::writeout(&io_data, request, 7);
    canceller.retract();
    close(fds[0]);
    return result;
}
#endif // UDA_TEST_CLIENT2

} // namespace

#ifdef UDA_TEST_CLIENT2
TEST_CASE( "uda::client::writeout to a closed peer returns -2, raises no SIGPIPE and changes no signal state",
           "[sigpipe]" )
{
    ScopedSigpipeAction counting(count_sigpipe);

    sigpipes = 0;
    const Disposition before;
    const int result = client2_write_to_closed_peer();
    const Disposition after;

    REQUIRE( result == -2 );
    REQUIRE( sigpipes == 0 );
    REQUIRE( after.same_as(before) );
    REQUIRE( !sigpipe_pending() );
}
#endif // UDA_TEST_CLIENT2

TEST_CASE( "A write to a closed peer fails with EPIPE, raises no SIGPIPE and changes no signal state", "[sigpipe]" )
{
    ScopedSigpipeAction counting(count_sigpipe);

    sigpipes = 0;
    const Disposition before;
    int write_errno = 0;
    REQUIRE( write_to_closed_peer(write_errno) < 0 );
    const Disposition after;

    REQUIRE( write_errno == EPIPE );
    REQUIRE( sigpipes == 0 );                    // not delivered, in this or any thread
    REQUIRE( after.same_as(before) );            // handler and mask as they were
    REQUIRE( !sigpipe_pending() );               // not left to be delivered later, when the guard's block ends
}

TEST_CASE( "The application's SIGPIPE disposition is untouched when it ignores the signal", "[sigpipe]" )
{
    ScopedSigpipeAction ignoring(SIG_IGN);

    const Disposition before;
    int write_errno = 0;
    REQUIRE( write_to_closed_peer(write_errno) < 0 );
    REQUIRE( write_errno == EPIPE );
    REQUIRE( Disposition().same_as(before) );
    REQUIRE( Disposition().action.sa_handler == SIG_IGN );
}

#else

TEST_CASE( "SIGPIPE does not exist on Windows", "[sigpipe]" ) {}

#endif
