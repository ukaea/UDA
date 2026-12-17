---
layout: default
title: Python
nav_order: 1
parent: Wrappers
---

## Using PyUDA with multiprocessing

PyUDA wrappers in the same process share one native client. Start workers with
`multiprocessing.get_context("spawn")` and configure `pyuda.Client.server` and
`pyuda.Client.port` inside each worker. Put the code that starts workers under
`if __name__ == "__main__":` in scripts. The installed example takes the host
and port of a running UDA server. It is installed with the PyUDA sources
(the `python-source` install component) and runs against any installed PyUDA,
for example a wheel installed with `pip`:

```sh
python <uda-install-dir>/python_installer/examples/parallel_client_demo.py uda.example.org 56565
```

With the GNU-style install layout the example is under
`<prefix>/share/uda/python_installer/examples/` instead. Use `--timeout` to
change the 10 second worker timeout.

On platforms that support `fork`, you can configure PyUDA in the parent (server,
port and properties) and then start a `fork` pool whose workers connect. The
parent must not have used the connection before forking. Making a request,
closing connections, or querying the server protocol version or UUID takes
ownership of the native client for that process; afterwards a forked child that
tries the same raises `pyuda.ClientException`, even if it constructs a new
wrapper. Reading or setting the server, port and properties does not.

`Client.test_connection(timeout=...)` checks that the configured server answers a
real UDA request (`help::help()`). The request is made by a fresh Python
interpreter started with the same environment, server and port, so it does not
use or change the native client of the calling process and is safe to call before
or after forking. The time to start that interpreter and import PyUDA is not
counted against `timeout` (starting is limited separately to 60 seconds):
`timeout` covers the connection and the server's reply, including TLS and
authentication where the server needs them. It returns `True` if the server
answered, `False` if the request failed (for example an authentication failure),
and raises `TimeoutError` if there is no reply in time. The native client retries
a refused connection for several seconds, so a server that is down normally shows
as a `TimeoutError`. It needs a Python interpreter to run: in a frozen or embedded
application (PyInstaller and the like), where `sys.executable` is the application itself,
it returns `False` with a warning; embedded hosts such as uWSGI or mod_wsgi, where
`sys.executable` is not Python, are not supported either. The helper interpreter runs
isolated (`-I`) with the caller's `sys.path`, so user-site `.pth` hooks such as those
of `pip install --user -e` are not processed.

`Client.test_tcp_connection(timeout=...)` is the quick check that the server
accepts a TCP connection within `timeout` seconds (`True`, `False` if refused,
`TimeoutError` on timeout). It checks reachability only, not the UDA protocol, TLS
or authentication. In the 2.10 release candidates `test_connection` was this TCP-only check.

## Interrupting and cancelling requests

A long request (for example a large read through a slow plugin) can be stopped
before it completes. Stopping a request aborts its whole server session: the
server process handling it exits, and the next request opens a new connection.

### Ctrl-C

Ctrl-C cancellation is **off by default**: Ctrl-C takes effect (raises `KeyboardInterrupt`) when
the request completes, as in earlier releases. To make it abort the request straight away, opt in
with `PYUDA_INTERRUPT_CANCEL=main` or `pyuda.Client.interruptible = "main"`. In `"main"` mode a
request is aborted only where Ctrl-C would raise `KeyboardInterrupt` in the requesting thread
anyway: the request is on the main thread and SIGINT has Python's default handler. Requests made
on other threads, and programs that install their own SIGINT handler, behave as in earlier releases.

`pyuda.Client.interruptible` chooses the behaviour for the whole process:

| Value | Ctrl-C aborts a request in progress |
|:------|:------------------------------------|
| `False` (default) | never: Ctrl-C takes effect when the request completes |
| `"main"` | on the main thread, while SIGINT has Python's default handler: for interactive sessions and scripts |
| `True` | on any thread, whatever SIGINT handler is installed (the handler still runs); requests on other threads raise `pyuda.CancelledException`: for threaded or GUI applications |

These Ctrl-C modes are separate from explicit cancellation: `get(..., cancellable=True)` plus
`pyuda.Client.cancel()` (below) lets one thread stop another thread's request, whatever the Ctrl-C mode.

The environment variable `PYUDA_INTERRUPT_CANCEL` (`0`, `main` or `1`) sets the
initial value without changing code. If SIGINT is ignored
(`signal.signal(signal.SIGINT, signal.SIG_IGN)`), Ctrl-C never aborts a request. Cancellation
applies only while a get (`get` / `get_batch`) is running; it never aborts a put or an idle session.

```py
import pyuda

client = pyuda.Client()
try:
    data = client.get("signal", "source")
except KeyboardInterrupt:
    print("interrupted")         # promptly if opted in; the next get() reconnects
```

### Cancelling from another thread

A request started with `cancellable=True` releases Python's global interpreter
lock while it waits, so that another thread (for example a GUI's Stop button) can
abort it with `pyuda.Client.cancel()`. The request raises `pyuda.CancelledException`.

```py
import threading
import pyuda

client = pyuda.Client()

def fetch():
    try:
        return client.get("signal", "source", cancellable=True)
    except pyuda.CancelledException:
        return None

worker = threading.Thread(target=fetch)
worker.start()
...
pyuda.Client.cancel()            # True if a request's session was aborted
```

`cancellable` is `False` by default. While a cancellable request is in flight, other
threads may:

- release references to earlier results, or to numpy arrays taken from them. The native
  free is deferred and performed as soon as the request has returned, raised or been
  cancelled;
- use numpy arrays they already obtained (see below); and
- call `Client.cancel()`.

Other threads must not do anything else with PyUDA while it is in flight:

- do not read any attribute of an earlier result or signal (`data`, `time`, `dims`,
  `label`, ...), or of anything obtained from one (dimensions, `time`, tree nodes).
  These are read lazily from client memory that the request may reallocate. Only numpy
  arrays already obtained are safe to use;
- do not start any other request, including another cancellable one;
- do not call `close_connection()`, `reset_connection()` or set a client property.

PyUDA raises `ClientException` when it detects such a read of an earlier result, but this is
a safeguard, not a guarantee: reading from another thread during a cancellable request
remains unsupported.

`get_batch()` also accepts `cancellable=True`; cancelling aborts the whole batch.

The `reuselasthandle` and `freeandreuselasthandle` client properties are incompatible
with PyUDA's reference-counted results. PyUDA relies on the GIL and is not supported
on free-threaded Python builds running with the GIL disabled.

### Limitations

- The server process is stopped promptly when the server is started per connection
  (xinetd, systemd), and its child processes are stopped with it. Through an SSH
  tunnel or a TCP proxy, and with servers older than this release, the request
  still returns promptly but the server only stops when the plugin call finishes.
- Work outside the server (database queries, other services) is not stopped.
- Ctrl-C while the client is still connecting does not abort the request.
- On Windows, only Ctrl-C in a console window aborts a request; the interrupt
  button in Jupyter does not.
- In a process forked while another thread was making a request, neither Ctrl-C
  nor `Client.cancel()` can abort the parent's request.

## Batch requests

`Client.get_batch(signals, sources)` gets several signals in one round trip. By default it is the original
all-or-nothing batch: it returns the data in order, and a failure raises the `ServerException` or `ClientException`
it always did, with any server.

`errors="raise"` is the same but says which request failed: a `BatchServerError` or `BatchClientError`, subclasses
of `ServerException` / `ClientException` (so existing handlers still catch them), with `index`, `signal`, `source`
and `code`:

```python
try:
    results = client.get_batch(["TESTPLUGIN::scalartest()", "NO::such()"], "", errors="raise")
except pyuda.ServerException as error:        # as before
    print(error.index, error.signal)           # on a BatchServerError
```

`errors="collect"` returns a `BatchItem(data, error)` for every request instead; a failed request has its
exception in `error`, not raised. The choice applies to that call only. With the `get_meta` property, the policies
give each result its own request's metadata (`data.meta`), where the default gives every result the last
request's. Both policies need protocol 11 on client and server and otherwise raise with code 18006 if collecting
(or if requesting metadata for several requests). `Client.cancel()` aborts the whole batch under every policy
(`CancelledException`, never an item's error); pass `cancellable=True` as for `get()`.
