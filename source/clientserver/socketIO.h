#pragma once

#ifndef UDA_CLIENTSERVER_SOCKETIO_H
#define UDA_CLIENTSERVER_SOCKETIO_H

// Waiting on, and writing to, a connected socket for the client and server read/write callbacks (plain and TLS).
//
// Stateless: no globals, no logging, no error stack; callers report. A descriptor is used for one call only and never
// kept, so a descriptor number that is closed and reused cannot be reached through a stale wait.
//
// A failed call returns -1 with errno set (WSAGetLastError() on Windows). The Windows codes are not mapped to the POSIX
// errno values: a caller that tests errno for ECONNRESET and the like sees those only from POSIX calls.
//
// POSIX waits with poll(), which has no descriptor-number limit (select() cannot represent a descriptor >= FD_SETSIZE).
// Windows waits with select(): there descriptors are not numbers into the set, so the limit does not apply.

#include <clientserver/export.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UDA_WAIT_READY    0     // readable/writable, or the peer hung up or the descriptor is in error (the next
                                // read()/write() reports which)
#define UDA_WAIT_TIMEOUT  1
#define UDA_WAIT_ERROR   (-1)   // the wait itself failed; errno (WSAGetLastError() on Windows) has the reason

// Milliseconds on a monotonic clock: only differences are meaningful
LIBRARY_API long long udaMonotonicMs();

// The idle limit for a client-supplied lifetime in seconds, in ms, so that 1000 * seconds cannot overflow an int: 0 for a
// negative value, and clamped to INT_MAX
LIBRARY_API long long udaIdleLimitMs(int seconds);

// Block until fd is readable (or writable) or timeout_ms has elapsed; timeout_ms < 0 waits without limit. An
// interrupted wait (EINTR) continues for the time that remains, measured on the monotonic clock.
LIBRARY_API int udaWaitReadable(int fd, long long timeout_ms);
LIBRARY_API int udaWaitWritable(int fd, long long timeout_ms);

// Write exactly count bytes: continues after a short write from where it stopped, retries when interrupted, and
// waits when the socket is non-blocking and full. Returns count, or -1 with errno set (WSAGetLastError() on Windows).
LIBRARY_API int udaWriteAll(int fd, const char* buf, int count);

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENTSERVER_SOCKETIO_H
