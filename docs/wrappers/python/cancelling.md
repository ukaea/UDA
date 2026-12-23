---
layout: default
title: Cancelling requests
nav_order: 3
parent: Python
grand_parent: Wrappers
---

# Python: cancelling requests

A long request (for example a large read through a slow plugin) can be stopped
before it completes. Stopping a request aborts its whole server session: the
server process handling it exits, and the next request opens a new connection.

## Ctrl-C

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

## Cancelling from another thread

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
pyuda.Client.cancel()            # True if a request's session was aborted (a get whose reply was already read still returns its data)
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

## Limitations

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
