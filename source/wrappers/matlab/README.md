# UDA MATLAB wrapper

`matpyuda.Client` calls UDA through `pyuda` using MATLAB's Python interface.
The first target is MATLAB R2023a with CPython 3.9. Select a Python version
supported by your MATLAB release and use a matching `pyuda` build.
See the [MathWorks Python compatibility table](https://www.mathworks.com/support/requirements/python-compatibility.html).

Stephen Dixon wrote the core wrapper in the standalone `matpyuda` project
and contributed it under [Apache-2.0](matlab/LICENCE.txt). The Python wheel
and MATLAB toolbox both include the licence.

## Windows desktop

1. Open the release's `matpyuda-<version>.mltbx` in MATLAB's Files panel.
   Installing the add-on puts the parent of `+matpyuda` on the MATLAB path.
2. In PowerShell, create a Python environment and install the matching
   `matpyuda` wheel. For R2023a with 64-bit CPython 3.9 already installed:

   ```powershell
   py -3.9 -m venv "$env:USERPROFILE\matpyuda-venv"
   & "$env:USERPROFILE\matpyuda-venv\Scripts\python.exe" -m pip install "C:\Downloads\matpyuda-<version>-py3-none-any.whl"
   ```

   Pip resolves `pyuda` and NumPy. Use a package index with a compatible
   `pyuda` wheel for your Python version and platform.
3. In a fresh MATLAB session, select that interpreter before using the client:

   ```matlab
   pyenv(Version=fullfile(getenv("USERPROFILE"), "matpyuda-venv", "Scripts", "python.exe"))
   which matpyuda.Client
   py.importlib.import_module("pyuda")
   py.importlib.import_module("matpyuda")
   client = matpyuda.Client();
   ```

## Managed deployment

Use the UDA source archive as the EasyBuild source for both parts. Use the
site's matching Python, NumPy and `pyuda` modules as dependencies, and install
the Python adapter with dependency resolution disabled. The `pyuda` module
supplies access to the UDA runtime.

An EasyBuild `PythonPackage` recipe can use the following settings once its
sources, Python and library dependencies are defined. The build environment
supplies setuptools, as required by `pyproject.toml`.

```python
start_dir = 'source/wrappers/matlab'
use_pip = True
use_pip_for_deps = False
installopts = '--no-build-isolation'
postinstallcmds = [
    'mkdir -p %(installdir)s/share/matpyuda',
    'cp -R %(start_dir)s/matlab/+matpyuda %(start_dir)s/matlab/LICENCE.txt '
    '%(installdir)s/share/matpyuda/',
]
modextrapaths = {'MATLABPATH': ['share/matpyuda']}
```

Let EasyBuild expose the installed Python adapter using the site's normal
Python search-path configuration. Load the module before starting MATLAB
and confirm with `pyenv` that MATLAB uses the Python from the module stack.

## Source checkout

With `pyuda` installed in MATLAB's selected Python environment, add
`source/wrappers/matlab/matlab` using MATLAB's `addpath` or `MATLABPATH`.
Install the adapter with `python -m pip install ./source/wrappers/matlab`
from the UDA root, or put `source/wrappers/matlab/python` on `PYTHONPATH`
before launching MATLAB.

## API

```matlab
client = matpyuda.Client();
client.server = "uda.example.org";
client.port = 56565;
help_text = client.get("HELP::HELP()");
results = client.get_batch(["HELP::HELP()", "HELP::VERSION()"]);
```

- `get(signal, source)` defaults to an empty source. It returns a string,
  `matpyuda.Signal`, a structured-data struct, or a video struct, depending on
  the response. Cap’n Proto tree responses raise `matpyuda:UnsupportedResult`.
- `get_batch(signals, sources)` accepts scalars, string vectors, or cell
  vectors of text. A scalar source, including a shot number, applies to the
  whole batch. A source vector must have one element per signal. Pass each
  complete query as its own element. Replace donor-style
  `get_batch("a,b", "shot1,shot2")` with
  `get_batch(["a","b"], ["shot1","shot2"])` so commas inside queries stay
  intact. Results are a row cell array in request order, including a
  `1-by-0` cell array for an empty batch. Server errors propagate from PyUDA.
- One-dimensional numeric data uses row vectors. Multidimensional data
  follows PyUDA axis order. Errors use PyUDA's values, including any zeros
  synthesized by the native client. A PyUDA `None` error value becomes empty
  in MATLAB. Metadata bytes are returned as `uint8`, and `signal_name` uses
  decoded text when available.
- Structured children are indexed by name in a dictionary. Repeated keys
  get numeric suffixes so every child can be accessed.
- Server, port and client properties are shared through PyUDA in the
  MATLAB Python process. Use `get_property`, `set_property`, and
  `reset_connection` to manage those settings.
- `get_text` and `get_file` require a server with the BYTES plugin and a
  path that the server allows the client to read.

## Build release artifacts

The **Build MATLAB toolbox** GitHub Actions workflow packages the core add-on
with MATLAB R2023a on a hosted Linux runner. Download the `.mltbx` from the
`matpyuda-toolbox` artifact on the workflow run. The workflow builds on
wrapper PRs targeting `develop`, relevant pushes to `develop`, version tags,
and manual runs. The Windows installation and MATLAB-to-Python smoke tests
use a separate MATLAB session.

From the UDA checkout root:

```sh
python -m pip wheel --no-deps ./source/wrappers/matlab --wheel-dir dist
matlab -batch 'addpath("source/wrappers/matlab"); build_toolbox(fullfile(pwd,"dist"))'
```

The wheel and the toolbox take their version from `pyproject.toml`.
The toolbox build requires a licensed MATLAB session with the
`ToolboxOptions` API. The core add-on UUID is
`e7e7919d-c7bd-405f-897a-2d61fbebcfed`. Dependent add-ons should use this
same identifier across core releases.

## Tests

With the wrapper paths configured, run these commands from the UDA root:

```sh
python -m unittest discover -s source/wrappers/matlab/tests -p test_python_adapter.py
```

```matlab
suite = "source/wrappers/matlab/tests";
assertSuccess(runtests(fullfile(suite, "test_core.m")))
```

For the local server smoke test, set `MATPYUDA_TEST_HOST` and
`MATPYUDA_TEST_PORT` for a UDA server with HELP and TESTPLUGIN enabled.
Optionally set `MATPYUDA_TEST_FILE` to a server-readable text fixture for
BYTES plugin coverage. Run `runtests(fullfile(suite, "test_local_server.m"))`.
The imported MAST server regressions are separate. Set
`MATPYUDA_MAST_HOST` and, if it differs from 56565, `MATPYUDA_MAST_PORT`,
then run `runtests(fullfile(suite, "test_mast_server.m"))`.

For an installation smoke test, start outside the checkout with only the
installed paths available. Check the resolved MATLAB and Python packages,
construct a client, and make a request against the local test server.
