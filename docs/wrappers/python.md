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

`Client.test_connection(timeout=...)` checks that the configured server accepts a
TCP connection within `timeout` seconds. It returns `True` if it does, `False` if
the connection fails, and raises `TimeoutError` on timeout. It checks reachability
only, not the UDA protocol, TLS or authentication, and it does not use the native
client, so it is safe to call before or after forking.
