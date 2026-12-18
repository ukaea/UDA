---
layout: default
title: Multiprocessing and connection checks
nav_order: 2
parent: Python
grand_parent: Wrappers
---

# Python: multiprocessing and connection checks

PyUDA keeps one native client per process, so a child process needs its own connection. Use `spawn` unless you have a reason not to.

## Spawn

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

## Fork

On platforms that support `fork`, you can configure PyUDA in the parent (server,
port and properties) and then start a `fork` pool whose workers connect. The
parent must not have used the connection before forking. Making a request,
closing connections, or querying the server protocol version or UUID takes
ownership of the native client for that process; afterwards a forked child that
tries the same raises `pyuda.ClientException`, even if it constructs a new
wrapper. Reading or setting the server, port and properties does not.

## Checking the connection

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
