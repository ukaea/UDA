#ifndef UDA_CLIENT_INTERRUPTCANCEL_H
#define UDA_CLIENT_INTERRUPTCANCEL_H

// Optional: let Ctrl-C (SIGINT) abort the session of a blocked get request, as
// udaCancelAPI() does, and then pass the interrupt on to the handler that was
// already installed (for Python, the one that raises KeyboardInterrupt).
//
// The handler is installed only for the duration of each get request, under the
// client's thread lock, and only when the application already handles SIGINT
// itself: if SIGINT is ignored or has its default disposition it is left alone.

namespace uda {
namespace client {

// Turn the behaviour on or off for the whole process (off by default).
// Returns the previous setting, or -1 if this build cannot support it.
int setInterruptCancel(bool enable);
bool interruptCancelEnabled();

// Override the process-wide setting for get requests made on the calling thread:
// 1 on, 0 off, negative to follow the process-wide setting again (the default).
// Returns 0, or -1 if this build cannot support it.
int setThreadInterruptCancel(int setting);

// Child of fork() only: remove a handler inherited from a request in progress in
// the parent (its scope never ends in the child). Async-signal-safe.
void resetInterruptCancelAfterFork();

// Installs the handler (if enabled) for the lifetime of one get request.
// Construct and destroy it while holding udaLockThread().
class InterruptCancelScope
{
public:
    InterruptCancelScope();
    ~InterruptCancelScope();

    InterruptCancelScope(const InterruptCancelScope&) = delete;
    InterruptCancelScope& operator=(const InterruptCancelScope&) = delete;

private:
    [[maybe_unused]] bool installed_ = false; // unused in FATCLIENT builds
};

} // namespace client
} // namespace uda

#endif // UDA_CLIENT_INTERRUPTCANCEL_H
