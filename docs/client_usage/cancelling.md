---
layout: default
title: Cancelling requests
nav_order: 7
parent: Using the UDA client
---

# Cancelling requests with the C API

This page describes the C API. Python: [Cancelling requests]({{ '/wrappers/python/cancelling/' | relative_url }}); C++: [Cancelling requests]({{ '/wrappers/cxx/cancelling/' | relative_url }}).

A request that is taking too long can be stopped from another thread or from a
signal handler with `udaCancelAPI()` (declared in `client/udaGetAPI.h`). This aborts
the whole server session: the blocked get request returns `UDA_REQUEST_CANCELLED`
(-19000), the server process handling it exits, and the next request opens a new
connection. A batch request is aborted as a whole.

Only a get (`idamGetAPI`, `idamGetBatchAPI`) in progress can be cancelled. While the
session is idle, during a put, or while the connection is still being set up,
`udaCancelAPI()` returns 0 and does nothing, because a put is not atomic on the server.
Cancellation (including Ctrl-C) is off by default.

| Function | Description |
|:---------|:------------|
| `int udaCancelAPI(void)` | Abort the current server session. Returns 1 if an abort was initiated (a get whose reply was already read still returns its data), 0 if no get was in progress (idle, put, still connecting) or an abort is already pending, -1 if unsupported (fat client). Thread- and async-signal-safe. |
| `int udaSetInterruptCancel(int enable)` | Let Ctrl-C (SIGINT) abort a request in progress, process-wide; off by default. Returns the previous setting, or -1 if unsupported. |
| `int udaGetInterruptCancel(void)` | The process-wide setting. |
| `int udaSetThreadInterruptCancel(int setting)` | Override the process-wide setting for requests made on the calling thread: 1 on, 0 off, negative to follow the process-wide setting. |

Which control to use:

- `udaSetInterruptCancel` / `uda::Client::setInterruptCancel` (process-wide): for single-threaded C and C++ tools where Ctrl-C should abort the request in progress.
- `udaSetThreadInterruptCancel` (per-thread): for hosts that choose which threads Ctrl-C may abort, as PyUDA does.
- `udaCancelAPI()` / `Client::cancel()` (explicit cancel): for another thread or a signal handler that decides to stop a request, e.g. a GUI Stop button. Independent of the Ctrl-C switches.

A forked child shares its parent's connection; the library resets its cancellation state in the
child itself (from a `pthread_atfork` handler registered at the first get), so the child cannot abort
the parent's session.

With Ctrl-C enabled, each get request temporarily installs its own SIGINT handler
(on Windows, a console control handler), which aborts the session and then calls
the handler the application had installed. Nothing is installed if SIGINT is ignored
or has its default disposition, and the application's handler is restored when the
request returns.

The client library is not thread-safe: other than `udaCancelAPI()`, do not call it
from another thread while a request is in progress. The error code of a cancelled
request can only be read on the thread that made it.

## What happens on the server, and limits

- The server process is stopped promptly, together with child processes started by
  plugins, when it is started per connection (xinetd, systemd `Accept=yes`) and the
  connection is direct. The client sends one byte of TCP urgent data and the server
  exits on `SIGURG` with status `128 + SIGURG` (151 on Linux, 144 on macOS).
  This works for plain TCP and for TLS (the urgent byte is outside the TLS stream).
- **Proxies and SSH tunnels.** SSH tunnels and most TCP proxies (nginx, HAProxy) do
  not forward urgent data. The client still returns promptly, but the server only
  stops when its current plugin call finishes, as before. The same holds for servers
  older than this release (they ignore the signal).
- **Connection limits.** Every aborted request costs a new connection and a new server
  process on the next request. Repeated cancel-and-retry multiplies servers and counts
  towards xinetd `per_source` and `cps` and systemd `MaxConnectionsPerSource`; a tight
  loop can get a shared xinetd service deactivated (10 s by default). Over SSH or a
  proxy, abandoned servers keep running until their plugin call returns.
- **Puts are never interrupted.** The server holds an abort pending while it receives a
  request, and for a put until the reply has been sent, so a put already running finishes
  writing and reports success before the server exits (the next request on that session
  then fails once, and the one after reconnects).
- **Security.** The abort is TCP urgent data, outside the TLS record stream, so an on-path
  attacker who can inject a TCP segment with URG set can end a session without breaking TLS
  (comparable to injecting a TCP reset). Puts are protected as above; gets are simply restarted
  by the client's next request. It cannot read or alter data.
- **Timing.** A cancel issued just as a get completes can return 1 while that get returns its
  data: check the get's own result. The session stays aborted, so the next get opens a new connection.
  Rarely, if the next get starts while that cancel is still running, the next get is the one cancelled.
- **Nested sessions.** When a server forwards a request to another server (the `uda`
  plugin), cancelling the original session stops the first server only; the downstream
  server's session is not cancelled and runs to completion.
- **Outside the server process.** Database queries and other remote services are not
  stopped. Plugin child processes get SIGTERM; processes that ignore it or leave the
  process group (daemons, `setsid`) are not stopped. `_exit` skips destructors, log
  flushing and the access-log entry for that request.
- A cancel that lands while data is already arriving may let the call return normally,
  with `UDA_REQUEST_CANCELLED` on the affected handles.
- The fat client does not support cancellation (`udaCancelAPI()` returns -1).
- Windows (client only): Ctrl-C in a console works through `SetConsoleCtrlHandler`;
  Ctrl-Break is not handled; the Jupyter interrupt button does not send Ctrl-C. It needs
  the library and the application to share a C runtime (MSVC `/MD`).
- Not wired up: IDL, MATLAB, Java.

