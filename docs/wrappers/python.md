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
and port of a running UDA server.

```sh
python path/to/examples/parallel_client_demo.py uda.example.org 56565
```

On platforms that support `fork`, workers can also initialize PyUDA themselves
if the parent forks before using native client state. Importing `pyuda` and
constructing a `Client()` are safe before the fork. Reading or setting the
server or port, using client properties, or making a request initializes native
state. After such a fork, a child that tries to use the inherited native state
raises `pyuda.ClientException`, even if it constructs a new wrapper.

`Client.test_connection(timeout=...)` probes the configured endpoint in a fresh
process with a timeout in seconds. It returns `True` when the server responds
to the help request, `False` on failure, and raises `TimeoutError` if the probe
exceeds the timeout. In a script, call it under the same main guard.
