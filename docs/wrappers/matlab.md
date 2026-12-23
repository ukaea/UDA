---
layout: default
title: MATLAB
nav_order: 4
parent: Wrappers
---

# MATLAB
{:.no_toc}

The MATLAB wrapper (`matpyuda.Client`) calls [PyUDA]({{ '/wrappers/python/' | relative_url }}) through MATLAB's Python
interface. It is maintained and packaged as an add-on (`.mltbx`) by the **Build MATLAB toolbox** workflow.

**Not tested for 2.10: no MATLAB licence was available; this page is written from the wrapper's source.** The MATLAB-side
text below is taken from `source/wrappers/matlab/matlab/+matpyuda/Client.m` and the wrapper's README. The Python adapter
underneath it (`pyuda.matlab`) was run against a local server, and the wrapper's Python tests pass
(`python -m unittest discover -s source/wrappers/matlab/tests -p "test_*.py"`: 13 tests).

## Contents
{:.no_toc}
1. TOC
{:toc}

## Install

1. Install PyUDA from the **same UDA release** as the toolbox in a Python environment that your MATLAB release
   supports (see the MathWorks Python compatibility table). The wrapper's README targets MATLAB R2023a with CPython 3.9 (R2023a supports Python 3.8 to 3.10); CI runs Python 3.10 and does not test 3.9.
2. Open the release's `matpyuda-<version>.mltbx` in MATLAB (Windows desktop), or put
   `source/wrappers/matlab/matlab` on the MATLAB path (`addpath`, or `MATLABPATH`) for a source checkout.
3. In a fresh MATLAB session, select the Python environment before the first Python call:

```matlab
pyenv(Version="C:\path\to\venv\Scripts\python.exe")   % Windows; use your own path
py.importlib.import_module("pyuda.matlab")
```

Installation details (managed deployments, Linux's bundled `libstdc++`, building the toolbox) are in the
[wrapper README](https://github.com/ukaea/UDA/blob/develop/source/wrappers/matlab/README.md).

## Get a signal

```matlab
client = matpyuda.Client();
client.server = "uda.example.org";
client.port = 56565;

version = client.get("HELP::VERSION()")            % a string
signal = client.get("TESTPLUGIN::array1dtest()");  % a matpyuda.Signal, on a server with TESTPLUGIN
signal.data                                         % the values
signal.dims(1).data                                 % the first dimension's coordinates
signal.label, signal.units, signal.errors
```

`server` and `port` are **process-wide**: setting them on one client changes every client in the MATLAB Python
process, because they are stored in PyUDA. `client.get(signal, source)` takes an optional source (default `""`).

## What `get` returns

| Server data | MATLAB value |
|:------------|:-------------|
| a string | `string` |
| numbers | `matpyuda.Signal` with `data`, `dims` (`matpyuda.SignalDim`: `data`, `label`, `units`), `description`, `units`, `label`, `signal_name`, `errors`, `meta` |
| a structure | a `struct`, with children as `node.children.<name>.data`; the original child names are in `node.child_names` |
| video | a struct (see `get_video_data.m`) |

A Cap'n Proto tree response raises `matpyuda:UnsupportedResult`. One-dimensional numeric data is a row vector;
multidimensional data follows PyUDA's axis order. The README lists the details of the type mapping.

## Several signals, files and options

```matlab
results = client.get_batch(["HELP::VERSION()", "HELP::HELP()"]);   % a row cell array, in request order
client.set_property("timeout", 30);
client.get_property("timeout")
client.reset_connection();
text = client.get_text("/path/on/server.txt");     % needs the BYTES plugin and an allowed path
client.get_file("/path/on/server", "local_name");
```

`get_batch(signals, sources)` takes scalars, string vectors or cell vectors; give one source per signal, or one for
the whole batch. Pass each complete query as its own element: `get_batch(["a","b"], ["shot1","shot2"])`, not
`get_batch("a,b", "shot1,shot2")`. Failures propagate from PyUDA as errors.
`set_property` takes the option names of [Client options]({{ '/client_usage/options/' | relative_url }}) (the lower-case
C names such as `timeout`: PyUDA lower-cases them).

## Legacy MEX interface

`source/wrappers/matlab` also contains an older MEX interface (`getIdamData.c`, `getIdamDoubleData.c`, `getData.m`).
`source/wrappers/CMakeLists.txt` does not build it (`add_subdirectory( matlab )` is commented out) and its own
`CMakeLists.txt` points at an Octave 3.8 path on a site machine. It is not supported: use `matpyuda`.
