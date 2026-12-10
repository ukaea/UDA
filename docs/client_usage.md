---
layout: default
title: Using the UDA client
nav_order: 5
---

# Using the UDA client 
{:.no_toc}

This section will describe the main features to be aware of in the UDA client library.

## Contents
{:.no_toc}
1. TOC 
{:toc}

## Connection details

Two fields define the server that a client will connect to: the server address (as an IP or DNS name) and a port number. These details can either be set as environment variables in the shell before launching your client application, or can be set through API functions (the exact syntax will depend on the wrapper you use). 

syntax using environment variables:
```sh
export UDA_HOST=<server_address>
export UDA_PORT=<port_number>
```

example syntax using the python wrapper:
```py
pyuda.Client.server = "<server_address>"
pyuda.Client.port = <port_number>
```

### Authentication

UDA currently supports authenticaed server access using SSL certificates. The options and certificate locations must be set using environment variables before you connect to an authenticated server. See the Authentication page for more details.

## Configuration flags and settings

There are a number of options that can be set to configure the client properties. 

### Timeout

When you establish a connection with a UDA server the same connection stays alive for either the duration of the client process (ie multiple data requests are all served by the same server) or when the server timeout duration has passed. 

There are currently 2 modes for how this timeout behavior works and a configuration option exists to toggle between the two. The first (and default) setting is where the timeout time describes the total lifetime of the server. Once this has passed the server process will be killed and a new one will start to server further requests from the client. The second setting is where the timeout time only accumulates between data requests and is reset after each one is fulfilled, so the server is only killed due to inactivity after a specified idle time. 

The value of the timeout duration is also customisable and by default is set to 10 minutes.

example syntax using the python wrapper:
```py

# query the current status of the IDLE_TIMEOUT flag (default is false for total-lifetime behaviour)
client.get_property(pyuda.Properties.IDLE_TIMEOUT)

# change the timeour mode to idle time instead of total lifetime
client.set_property(pyuda.Properties.IDLE_TIMEOUT, True)

# change the timeout duration from 600s (default) to 30 seconds
client.set_property(pyuda.Properties.TIMEOUT, 30)

```

### Type-casting of returned data

A number of flags exist to force a conversion of returned data to a specific data type. These optionas all default to false which means the original data type from the data source will be returned unless otherwise specified. 

```py

# cast data to double precision floating point numbers
client.set_property(pyuda.Properties.GET_DATA_DOUBLE, True)

# cast dimension data to double precision floating point numbers
client.set_property(pyuda.Properties.GET_DIM_DOUBLE, True)

# cast time data to double precision floating point numbers
client.set_property(pyuda.Properties.GET_TIME_DOUBLE, True)
```

### Ignoring dimension data

UDA usually returns array data in a rich structure containing the data itself along with labels, units, and dimension data. Dimensions could be the time points the data was recorded at for a 1D array, or perhaps time and 2 position vectors for a 3D array. 

An option exists to request just the data itself and not any dimension values. The default behaviour is dimension data is always returned to the client where it exists. 

```py
client.set_property(pyuda.Properties.GET_NO_DIM_DATA, True)

```

## Cancelling requests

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
| `int udaCancelAPI(void)` | Abort the current server session. Returns 1 if an abort was initiated, 0 if no get was in progress (idle, put, still connecting) or an abort is already pending, -1 if unsupported (fat client). Thread- and async-signal-safe. |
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

### What happens on the server, and limits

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
- **Timing.** A cancel issued just as a get completes can leave the abort pending for the next
  get on that session, which may then be cancelled instead.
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
- Not wired up: client2 (experimental), Fortran, IDL, MATLAB, Java.

## TODO: The get and put APIs

### TODO: calling plugin functions

### TODO: subsetting syntax
