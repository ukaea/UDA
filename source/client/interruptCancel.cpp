#include "interruptCancel.h"

#include <atomic>
#include <csignal>

#ifdef _WIN32
#  include <winsock2.h> // before windows.h, as elsewhere in the client
#  include <windows.h>
#endif

#include "connection.h"

#if !defined(FATCLIENT)
namespace {

std::atomic<bool> enabled{false};
thread_local int thread_setting = -1; // negative: follow `enabled`

bool enabled_for_this_thread()
{
    return thread_setting >= 0 ? thread_setting > 0 : enabled.load();
}

} // namespace
#endif

#if defined(FATCLIENT)

// No server session to abort.
int uda::client::setInterruptCancel(bool) { return -1; }
bool uda::client::interruptCancelEnabled() { return false; }
int uda::client::setThreadInterruptCancel(int) { return -1; }
void uda::client::resetInterruptCancelAfterFork() {}
uda::client::InterruptCancelScope::InterruptCancelScope() = default;
uda::client::InterruptCancelScope::~InterruptCancelScope() = default;

#elif defined(_WIN32)

// Windows: console Ctrl-C is delivered to handlers registered with
// SetConsoleCtrlHandler, newest first, each on a new thread. The C runtime's
// SIGINT emulation (used by Python's signal module) is one of them. Returning
// FALSE passes the event on to it, so the application's SIGINT handler still runs.

namespace {

BOOL WINAPI on_console_ctrl(DWORD type)
{
    if (type == CTRL_C_EVENT) {
        cancelConnection();
    }
    return FALSE;
}

bool application_handles_sigint()
{
    // The C runtime has no way to query a disposition without setting one.
    auto previous = signal(SIGINT, SIG_IGN);
    signal(SIGINT, previous);
    return previous != SIG_ERR && previous != SIG_IGN && previous != SIG_DFL;
}

} // namespace

int uda::client::setInterruptCancel(bool enable) { return enabled.exchange(enable) ? 1 : 0; }
bool uda::client::interruptCancelEnabled() { return enabled.load(); }
int uda::client::setThreadInterruptCancel(int setting)
{
    thread_setting = setting < 0 ? -1 : (setting > 0 ? 1 : 0);
    return 0;
}

void uda::client::resetInterruptCancelAfterFork() { thread_setting = -1; } // no fork() on Windows

uda::client::InterruptCancelScope::InterruptCancelScope()
{
    if (enabled_for_this_thread() && application_handles_sigint()) {
        installed_ = SetConsoleCtrlHandler(on_console_ctrl, TRUE) != 0;
    }
}

uda::client::InterruptCancelScope::~InterruptCancelScope()
{
    if (installed_) {
        SetConsoleCtrlHandler(on_console_ctrl, FALSE);
    }
}

#else

// POSIX: replace the SIGINT action for the duration of the request, chaining to
// the previous action. `previous` is only written under udaLockThread(), before
// our handler is installed.

namespace {

struct sigaction previous = {};

void on_sigint(int signum, siginfo_t* info, void* context)
{
    cancelConnection(); // lock-free and async-signal-safe

    if (previous.sa_flags & SA_SIGINFO) {
        if (previous.sa_sigaction != nullptr) {
            previous.sa_sigaction(signum, info, context);
        }
    } else if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN) {
        previous.sa_handler(signum);
    }
}

bool is_ours(const struct sigaction& action)
{
    return (action.sa_flags & SA_SIGINFO) && action.sa_sigaction == on_sigint;
}

} // namespace

int uda::client::setInterruptCancel(bool enable) { return enabled.exchange(enable) ? 1 : 0; }
bool uda::client::interruptCancelEnabled() { return enabled.load(); }
int uda::client::setThreadInterruptCancel(int setting)
{
    thread_setting = setting < 0 ? -1 : (setting > 0 ? 1 : 0);
    return 0;
}

uda::client::InterruptCancelScope::InterruptCancelScope()
{
    if (!enabled_for_this_thread()) {
        return;
    }

    struct sigaction current = {};
    if (sigaction(SIGINT, nullptr, &current) != 0 || is_ours(current)) {
        return;
    }
    if (!(current.sa_flags & SA_SIGINFO) && (current.sa_handler == SIG_DFL || current.sa_handler == SIG_IGN)) {
        return; // the application does not handle SIGINT: leave its disposition alone
    }

    previous = current;

    struct sigaction action = {};
    action.sa_sigaction = on_sigint;
    action.sa_mask = current.sa_mask;
    action.sa_flags = SA_SIGINFO | (current.sa_flags & (SA_ONSTACK | SA_RESTART));
    installed_ = sigaction(SIGINT, &action, nullptr) == 0;
}

void uda::client::resetInterruptCancelAfterFork()
{
    thread_setting = -1;
    struct sigaction current = {};
    if (sigaction(SIGINT, nullptr, &current) == 0 && is_ours(current)) {
        sigaction(SIGINT, &previous, nullptr);
    }
}

uda::client::InterruptCancelScope::~InterruptCancelScope()
{
    if (!installed_) {
        return;
    }
    // If something replaced our handler during the request, keep its choice.
    struct sigaction current = {};
    if (sigaction(SIGINT, nullptr, &current) == 0 && is_ours(current)) {
        sigaction(SIGINT, &previous, nullptr);
    }
}

#endif
