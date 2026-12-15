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

There are a number of options that can be set to configure the client properties. Each option is held per client thread and is sent to the server with every request, so a change takes effect from the next request onwards.

### Setting options from each API

The same options are available from every API, under slightly different names (see the table below).

```py
# python
client.set_property(pyuda.Properties.GET_DATA_DOUBLE, True)    # switch a flag on
client.set_property(pyuda.Properties.GET_DATA_DOUBLE, False)   # back to the default
client.set_property(pyuda.Properties.TIMEOUT, 30)              # options that take a value
client.get_property(pyuda.Properties.GET_DATA_DOUBLE)
```

```cpp
// C++
uda::Client client;
client.setProperty(uda::PROP_DATADBLE, true);
client.setProperty(uda::PROP_TIMEOUT, 30);
int value = client.property(uda::PROP_DATADBLE);
```

```c
/* C: property names are case-insensitive */
udaSetProperty("get_datadble");
udaSetProperty("timeout=30");
int value = udaGetProperty("get_datadble");
udaResetProperty("get_datadble");   /* one option back to its default */
udaResetProperties();               /* every option back to its default */
```

### Available options

All flags default to off. "Server" in the last column means the option changes what the server sends; "Client" means it changes how the client library hands data back to you; "Plugin" means it is passed to the data-access plugin, and only plugins that support it act on it.

| Python (`pyuda.Properties.`) | C++ (`uda::`) | C (`udaSetProperty`) | Default | Effect | Applied by |
|:--|:--|:--|:--|:--|:--|
| `GET_DATA_DOUBLE` | `PROP_DATADBLE` | `get_datadble` | off | Return data as double precision. | Server |
| `GET_DIM_DOUBLE` | `PROP_DIMDBLE` | `get_dimdble` | off | Return all dimension (coordinate) data as double precision. | Server |
| `GET_TIME_DOUBLE` | `PROP_TIMEDBLE` | `get_timedble` | off | Return the time dimension as double precision. | Server |
| `GET_NO_DIM_DATA` | `PROP_NODIMDATA` | `get_nodimdata` | off | Return the data without its dimension data. | Server |
| `NO_DIM_COMPRESSION` | `PROP_NO_DIM_COMPRESSION` | `noDimCompression` | off | Always send dimension data as full arrays. See [Dimension compression](#dimension-compression). | Server |
| `GET_SCALAR` | `PROP_SCALAR` | `get_scalar` | off | Reduce rank-1 data to a scalar when its dimension values are all zero. | Server |
| `GET_AS_IS` | `PROP_ASIS` | `get_asis` | off | Return data as stored in the archive, without the corrections described in the metadata catalogue. | Server |
| `GET_UNCALIBRATED` | `PROP_UNCAL` | `get_uncal` | off | Skip the calibration correction. | Server |
| `GET_NOT_OFFSET` | `PROP_NOTOFF` | `get_notoff` | off | Skip the timing offset correction. | Server |
| `META` | `PROP_META` | `get_meta` | off | Also return the database records used to locate and correct the data. | Server |
| `GET_BYTES` | `PROP_BYTES` | `get_bytes` | off | Return raw ADC values, without applying calibration. | Plugin |
| `ALT_DATA` | `PROP_ALTDATA` | `altData` | off | Use alternative (legacy) signal names, such as the efit++ legacy efm names. | Server |
| `ALT_RANK` | `PROP_ALTRANK` | `altRank=<n>` | 0 | Choose which alternative source to use with `ALT_DATA`. | Plugin |
| `DB_ONLY` | `PROP_DB_ONLY` | `dbOnly` | off | Fail requests for signals not in the metadata database, with no fall-back to a file lookup. | Plugin |
| `GET_BAD` | `PROP_BAD` | `get_bad` | off | Return data even when its status marks it as bad. By default the data accessors return nothing for bad data. | Client |
| `GET_SYNTHETIC` | `PROP_SYNTHETIC` | `get_synthetic` | off | Return synthetic data generated from the data's error model, where one is defined. | Client |
| `TIMEOUT` | `PROP_TIMEOUT` | `timeout=<seconds>` | 600, or `UDA_TIMEOUT` | How long the server stays alive. See [Timeout](#timeout). | Server |
| `IDLE_TIMEOUT` | `PROP_IDLE_TIMEOUT` | `idleTimeout` | off | Count the timeout as idle time between requests rather than total lifetime. | Server |
| `VERBOSE` | `PROP_VERBOSE` | `verbose` | off | Client log level INFO. | Client |
| `DEBUG` | `PROP_DEBUG` | `debug` | off | Client log level DEBUG. | Client |
| `FILE_CACHE` | — | `fileCache` | off | Save data to local cache files; they are read back only in builds with memcached support (see the release notes, Known limitations). Not used while `UDA_AUTH_TOKEN` is set (see [Authentication](authentication.md#client-caches)). | Client |
| `REUSE_LAST_HANDLE` | — | `reuseLastHandle` | off | Reuse the last data handle for the next request. The application must already have freed it. | Client |
| `FREE_AND_REUSE_LAST_HANDLE` | — | `freeAndReuseLastHandle` | off | Free the data held by the last handle and reuse that handle for the next request. | Client |

Notes:
- Resetting `VERBOSE` or `DEBUG` turns client logging off entirely, whichever of the two was set.
- `TIMEOUT` and `ALT_RANK` take a number: in Python pass it as the value, for example `client.set_property(pyuda.Properties.ALT_RANK, 2)`. All other options are on/off flags.
- Options marked "Plugin" do nothing unless the plugin serving the request supports them.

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

### Dimension compression

Dimension data is often evenly spaced, such as time samples at a fixed rate. Instead of sending every value, the server can send a small model, a start value and a step, and the client library rebuilds the full array when the data arrives. This makes responses smaller and is invisible to your code: you always get the full dimension array back.

#### Behaviour from protocol version 11

When both the client and the server use protocol version 11 or later:

- **Compression is lossless.** The server only compresses a dimension if the client will rebuild every value bit-for-bit identically. Otherwise the full array is sent. Most evenly spaced data, including data made by `numpy.arange` and `numpy.linspace`, still compresses.
- **You can switch it off.** With `NO_DIM_COMPRESSION` set, the server always sends dimension data as full arrays.
- **Models are checked.** Some plugins supply their own compressed dimension model. The server checks it before sending and returns an error rather than bad dimension data. The client also checks a model before rebuilding it, and reports a specific error (codes 44 and 45) instead of a generic protocol error.

```py
# always receive dimension data as full arrays
client.set_property(pyuda.Properties.NO_DIM_COMPRESSION, True)
```

```cpp
client.setProperty(uda::PROP_NO_DIM_COMPRESSION, true);
```

```c
udaSetProperty("noDimCompression");
```

You might switch compression off to compare data from different sources exactly, or while investigating a suspected problem with dimension data. With lossless compression there is normally no need to.

#### Older clients and servers

- **Before protocol version 11**, compression was always on and could not be switched off. Each rebuilt value could differ from the original by a few units in the last place, and the error could grow along long arrays. Some plugin-supplied models were also sent and rebuilt without any checks.
- **An older client talking to a newer server** still gets compressed dimensions, but only where the older client's own rebuilding method reproduces the values exactly. It cannot switch compression off, because older clients do not send that option.
- **A newer client talking to an older server** gets the older behaviour. Setting `NO_DIM_COMPRESSION` has no effect. A newer client decodes evenly spaced dimensions as `start + i*step`, where an older client accumulated the step, so values from a 2.9.3 server can differ from what 2.9.3 clients show in the last few bits. See `docs/protocol/protocol-11.md`.

## Batch requests

Several signals can be fetched in one round trip, which matters on a high-latency link:

```c
const char* signals[] = {"TESTPLUGIN::scalartest()", "TESTPLUGIN::test12()"};
const char* sources[] = {"", ""};
int handles[2];
int rc = idamGetBatchAPI(signals, sources, 2, handles);   // all or nothing, as always
```

`idamGetBatchAPIEx` (not in the fat client, where it returns `UDA_BATCH_UNSUPPORTED`) also tells you which request failed, and with `UDA_BATCH_COLLECT` returns the results
of the others:

```c
UDA_BATCH_ITEM items[2];
UDA_BATCH_ERROR failure;
int rc = idamGetBatchAPIEx(signals, sources, 2, UDA_BATCH_COLLECT, items, &failure);
// rc == 0: for each item, items[i].handle >= 0 or items[i].error.{index, code, message}
// rc < 0: the whole call failed (failure.index is the request, or -1)
```

The policy applies to that call only. Raise mode fails the whole call at the first failing request and
reports its index in `failure`. Collect, and metadata for more than one request, need protocol 11 on both
peers, otherwise the call fails with `UDA_BATCH_UNSUPPORTED` (18006) and the connection remains usable.
In C++ use `client.get_batch(signals, sources, uda::BatchErrorPolicy::Collect)`; in Python
`client.get_batch(signals, sources, errors="collect")`. Without a policy the batch is the original one. See [API changes](api_changes.md).

In collect mode, an invalid compressed-dimension model on one item fails only that item, with error 44 (`UNCOMPRESS_INVALID_MODEL`) or 45 (`UNCOMPRESS_UNKNOWN_METHOD`); a memory-allocation failure while expanding dimensions remains a connection-level error.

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
