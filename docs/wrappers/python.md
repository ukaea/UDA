---
layout: default
title: Python
nav_order: 1
parent: Wrappers
has_children: true
---

# Python (PyUDA)
{:.no_toc}

PyUDA is the Python interface to the UDA client library. It returns data as NumPy arrays.

## Contents
{:.no_toc}
1. TOC
{:toc}

## Install

```sh
python3 -m venv venv && . venv/bin/activate
python -m pip install pyuda
```

Wheels are published on PyPI. To build PyUDA from a UDA source build instead, see
[Client installation]({{ '/client_installation/' | relative_url }}).

## Get a signal

```py
import pyuda

pyuda.Client.server = "uda.example.org"   # or set UDA_HOST
pyuda.Client.port = 56565                 # or set UDA_PORT; 56565 if neither is set

client = pyuda.Client()
print(client.get("help::version()", "").str)       # a string result, answered by any server: '2.10.0' for a 2.10.0 server
print(client.get("help::help()", "").str)          # lists the HELP plugin's functions
```

`Client.get(signal, source="")` takes the signal name and the data source. What they mean is up
to the server's plugins: `plugin::function(arg=value)` calls a plugin function directly. The `help::`
requests are answered by the HELP plugin, which every default server registers (`help::version()` returns
the server build's version string, `help::help()` lists the HELP functions; `help::services()` lists the
plugins the server has).

For numeric data, this example uses the TESTPLUGIN test plugin:

```py
signal = client.get("testplugin::array1dtest()", "")
print(signal.rank, signal.data.shape)             # 1 (100,)
print(signal.data[:3])                             # [0. 1. 2.]
print(signal.dims[0].data[:3])                     # [0 1 2]
```

A default server does not register TESTPLUGIN: the request fails with `Error locating data plugin`.
The server's administrator enables it by pointing `UDA_PLUGIN_CONFIG` at `udaPlugins.test.conf`, or with `install_plugin install TESTPLUGIN` (see the test plugins note in
[Server installation: packages]({{ '/server_installation/packages/' | relative_url }})). All the `testplugin::` examples on these pages need this.

`server` and `port` belong to the class `pyuda.Client`, not to an instance, so they apply to
every client in the process. If you set neither, the client uses `UDA_HOST` and `UDA_PORT`
from the environment (see [Connecting]({{ '/client_usage/connecting/' | relative_url }})).

## What `get` returns

| Data on the server | Python object | Read it with |
|:-------------------|:--------------|:-------------|
| Numbers, one or more dimensions | `pyuda.Signal` | `.data` (NumPy array), `.dims`, `.errors`, `.label`, `.units`, `.description`, `.rank`, `.shape`, `.time` |
| A single string | `pyuda.String` | `.str`, or `str(result)` |
| A structure | `pyuda.StructuredData` | attributes, `.children`, `.display()`, `result["path/to/child"]` |
| Video data (`StructuredData` of type `VIDEO`) | `pyuda.Video` | see `source/wrappers/python/pyuda/_video.py` |

### Numeric signals

```py
signal = client.get("testplugin::array1dtest()", "")

signal.data            # numpy array, dtype float64 here
signal.errors          # numpy array of the same shape; zeros if the server sent no errors
signal.label, signal.units, signal.description   # strings, empty if the server sent none
signal.dims            # list of pyuda.Dim, one per axis of signal.data
signal.dims[0].data    # numpy array: the coordinate values (here 0..99)
signal.dims[0].label, signal.dims[0].units
signal.time            # the time dimension as a Dim, or None if there is none
```

Dimensions are listed in the same order as the axes of `signal.data`. For a signal with more
than one dimension and a time axis, `client.get(..., time_first=True)` or `time_last=True` puts the
time axis first or last. For a time axis that is neither the first nor the last dimension
that raises `NotImplementedError`.

The arrays are views of memory owned by the client. To keep a result after the next request
or after closing the connection, copy it:

```py
owned = signal.clone()                 # a pyuda.DataOwningSignal: the arrays are copied
text = signal.jsonify()                # JSON, with the arrays base64-encoded
```

A `Signal` can also be pickled: pickling copies the data in the same way.

### Strings and structures

```py
text = client.get("help::help()", "")          # pyuda.String
print(text.str)

tree = client.get("testplugin::test4()", "")   # pyuda.StructuredData
tree.display()                                 # prints the node and its attributes
print(tree.value)                              # '012345678901234567890'
```

Attribute names that are not valid Python identifiers are changed (characters other than letters,
digits and `_` become `_`), and a name that clashes with a Python keyword or a `StructuredData`
attribute gets a `_` appended.

### Files from the server

If the server runs the BYTES plugin and allows the path (`UDA_DOWNLOADABLE_PATHS` on the server),
`client.get_text("/path/on/server.txt")` returns the file as a string, and
`client.get_file("/path/on/server", "local_name")` downloads it. Without
`UDA_DOWNLOADABLE_PATHS` set on the server (or its legacy name `UDA_ALLOWED_PATHS`) the request fails with `Bad Path Provided`.

## More

- [Errors, options and connection checks]({{ '/wrappers/python/errors-and-options/' | relative_url }}): exceptions, several signals at once, options, closing the connection.
- [Batch requests]({{ '/wrappers/python/batch/' | relative_url }}): per-request errors and metadata.
- [Multiprocessing and connection checks]({{ '/wrappers/python/multiprocessing/' | relative_url }}).
- [Cancelling requests]({{ '/wrappers/python/cancelling/' | relative_url }}): Ctrl-C, other threads, limits.
- Authentication and TLS for the client are set up with environment variables: see
  [Authentication]({{ '/authentication/' | relative_url }}).

## Where each old section went

These sections moved; the old links still land on this page.

| Old section | Now |
|:--|:--|
| <a id="using-pyuda-with-multiprocessing"></a>Using PyUDA with multiprocessing | [Multiprocessing and connection checks]({{ '/wrappers/python/multiprocessing/' | relative_url }}) |
| <a id="interrupting-and-cancelling-requests"></a>Interrupting and cancelling requests | [Cancelling requests]({{ '/wrappers/python/cancelling/' | relative_url }}) |
| <a id="ctrl-c"></a>Ctrl-C | [Cancelling requests: Ctrl-C]({{ '/wrappers/python/cancelling/#ctrl-c' | relative_url }}) |
| <a id="cancelling-from-another-thread"></a>Cancelling from another thread | [Cancelling requests: from another thread]({{ '/wrappers/python/cancelling/#cancelling-from-another-thread' | relative_url }}) |
| <a id="limitations"></a>Limitations | [Cancelling requests: limitations]({{ '/wrappers/python/cancelling/#limitations' | relative_url }}) |
| <a id="batch-requests"></a>Batch requests | [Batch requests]({{ '/wrappers/python/batch/' | relative_url }}) |
