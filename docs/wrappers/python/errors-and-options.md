---
layout: default
title: Errors, options and connection checks
nav_order: 4
parent: Python
grand_parent: Wrappers
---

# Python: errors, options and connection checks

## Errors

```py
try:
    client.get("testplugin::errortest(test=1)", "")
except pyuda.ServerException as error:
    print(error)            # Test #1 of Error State Management
```

All exceptions derive from `pyuda.UDAException`:

| Exception | Raised when |
|:----------|:------------|
| `ServerException` | the request failed with a positive error code: an error reported by a plugin, an unknown plugin or function, an unreachable server |
| `ClientException` | the request failed with a negative (client-side) error code, or PyUDA's own checks fail (for example using the client from a forked child, see [Multiprocessing]({{ '/wrappers/python/multiprocessing/' | relative_url }})) |
| `CancelledException` | the request was aborted: see [Cancelling requests]({{ '/wrappers/python/cancelling/' | relative_url }}) |
| `BatchServerError`, `BatchClientError` | a failed request of a batch: see [Batch requests]({{ '/wrappers/python/batch/' | relative_url }}) |
| `UDAException` itself | the request failed without an error message |
| `ProtocolException`, `InvalidUseException` | defined, but not raised by any code path in PyUDA 2.10 |

## Several signals at once

```py
results = client.get_batch(["testplugin::scalartest()", "testplugin::array1dtest()"], "")
```

`get_batch` returns the results in request order. See [Batch requests]({{ '/wrappers/python/batch/' | relative_url }})
for what happens when one of them fails.

## Options

```py
client.set_property(pyuda.Properties.TIMEOUT, 30)               # a value
client.set_property(pyuda.Properties.GET_DATA_DOUBLE, True)     # a flag on
print(client.get_property(pyuda.Properties.TIMEOUT))            # 30
client.set_property(pyuda.Properties.GET_DATA_DOUBLE, False)    # a flag off
```

`set_property`, `get_property` and the `Properties` names are described in
[Client options]({{ '/client_usage/options/' | relative_url }}). They apply to the calling thread
(except `VERBOSE` and `DEBUG`, which set the process-wide log level) and take effect from the next request.

## Check the server and close the connection

```py
print(pyuda.Client.test_tcp_connection(timeout=2))   # True if the server accepts a TCP connection
print(pyuda.Client.test_connection(timeout=5))       # True if help::help() is answered
print(client.query_server_info())                    # software and protocol version, server UUID, host, port
client.close_connection()                            # closes the connection; the next request opens a new one
```

`test_connection` and `test_tcp_connection` are described in
[Multiprocessing and connection checks]({{ '/wrappers/python/multiprocessing/' | relative_url }}).
Clients do not need to be closed explicitly: the connection ends when the process exits.
