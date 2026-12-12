# UDA MATLAB wrapper

`matpyuda.Client` calls UDA through `pyuda` using MATLAB's Python interface.
The initial target pairing is MATLAB R2023a with CPython 3.9 (R2023a supports
Python 3.8 to 3.10). The CI job runs the newest supported Python, 3.10, with
Python out of process. The Python side has been checked with NumPy 2.0.2, the
newest NumPy with Python 3.9 wheels; CI does not test Python 3.9. The
`test_core` job of the **Build MATLAB toolbox** workflow runs `test_core.m` on
R2023a with Python 3.10 out of process on Linux. Select a Python version
supported by your MATLAB release and use a matching `pyuda` build.
See the [MathWorks Python compatibility table](https://www.mathworks.com/support/requirements/python-compatibility.html).

The `pyuda.matlab` Python module behind the client is experimental. It exists
to serve this toolbox and may change after UDA 2.10.

## Windows desktop

1. Open the release's `matpyuda-<version>.mltbx` in MATLAB's Files panel.
   Installing the add-on puts the parent of `+matpyuda` on the MATLAB path.
2. In PowerShell, create a Python environment and install PyUDA from the same
   UDA release as the toolbox. With R2023a and 64-bit CPython 3.9, replace
   `<version>` with the release version:

   ```powershell
   py -3.9 -m venv "$env:USERPROFILE\matpyuda-venv"
   & "$env:USERPROFILE\matpyuda-venv\Scripts\python.exe" -m pip install "pyuda==<version>"
   ```

   Use a package index with the matching Windows wheel, or pass the path to
   that wheel to pip. PyUDA supplies the `pyuda.matlab` adapter and depends on
   NumPy.
3. In a fresh MATLAB session, select that interpreter before using the client:

   ```matlab
   pyenv(Version=fullfile(getenv("USERPROFILE"), "matpyuda-venv", "Scripts", "python.exe"))
   which matpyuda.Client
   py.importlib.import_module("pyuda.matlab")
   client = matpyuda.Client();
   ```

## Managed deployment

Make the MATLAB module depend on the site's matching `pyuda` module, which
supplies the adapter and access to the UDA runtime. From the UDA source
archive, install the MATLAB package and licence into the module prefix:

```sh
install -d "$prefix/share/matpyuda"
cp -R source/wrappers/matlab/matlab/+matpyuda \
  source/wrappers/matlab/matlab/LICENCE.txt "$prefix/share/matpyuda/"
```

Set `modextrapaths = {'MATLABPATH': ['share/matpyuda']}` in the EasyBuild
recipe. Load the module before starting MATLAB and confirm with `pyenv` that
MATLAB uses the Python from the module stack.

## Source checkout

Install PyUDA built from this checkout in MATLAB's Python environment. Add
`source/wrappers/matlab/matlab` using MATLAB's `addpath` or `MATLABPATH`.

MATLAB extensions such as `uda-mast` can subclass `pyuda.matlab.Client` from
Python and use the core `.mltbx` as their MATLAB add-on dependency.

## Linux: MATLAB's bundled libstdc++

On Linux, MATLAB loads its own `libstdc++.so.6` from
`<matlabroot>/sys/os/glnxa64`, including into the out-of-process Python host.
R2023a's copy is older than the one `pyuda` is built against on current
distributions, so importing `pyuda` fails with an error naming a missing
`GLIBCXX_3.4.29` (or later) symbol version. Setting `LD_PRELOAD` does not help
with Python out of process. CI works around this by renaming MATLAB's copy so
the system library is used:

```sh
mv "<matlabroot>/sys/os/glnxa64/libstdc++.so.6" \
   "<matlabroot>/sys/os/glnxa64/libstdc++.so.6.bak"
```

This changes the MATLAB installation for all of its users, so on shared
systems agree it with whoever administers MATLAB, or build `pyuda` against a
toolchain no newer than MATLAB's libstdc++. To undo it, rename the `.bak` file
back. Reinstalling or updating MATLAB may restore the bundled library.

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
  in MATLAB. Python integers map to `int64`, or `uint64` above `intmax('int64')`.
  Metadata bytes are returned as `uint8`, and `signal_name` uses
  decoded text when available.
- Structured children are a struct with one field per child, read as
  `node.children.<name>.data`. Field names come from
  `matlab.lang.makeValidName` and `makeUniqueStrings`, so `1st-child`
  becomes `x1st_child`, `a b` becomes `aB` (spaces are removed and the next
  letter is capitalised), and repeated names get `_1`, `_2` suffixes. The
  original names are in `node.child_names`, in the same order as
  `fieldnames(node.children)`. A node with no children has
  `children = []`. Attribute names follow the same rule, and `name`,
  `children` and `child_names` are reserved.
- The `server` and `port` properties and the client properties are
  process-wide: they are stored in PyUDA, so setting them on one
  `matpyuda.Client` changes every client in the MATLAB Python process. Use `get_property`, `set_property`, and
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
matlab -batch 'addpath("source/wrappers/matlab"); build_toolbox(fullfile(pwd,"dist"))'
```

The existing PyUDA wheel build packages `pyuda.matlab`. The toolbox version matches the CMake project version: the release tag
(`X.Y.Z`), or `X.Y.Z.N` for a build `N` commits after it.
For a development toolbox artifact, install PyUDA built from the same commit.
When building from a release archive, pass the version as the second
argument to `build_toolbox`.
The toolbox build requires a licensed MATLAB session with the
`ToolboxOptions` API. The core add-on UUID is
`e7e7919d-c7bd-405f-897a-2d61fbebcfed`. Dependent add-ons should use this
same identifier across core releases.

## Tests

The suites differ in what they need to run. Run these from the UDA root with the
wrapper paths configured.

| Suite | Needs | Run in CI |
| --- | --- | --- |
| `test_python_adapter.py`, `test_portable_fixtures.py` | installed `pyuda` and NumPy | `cmake.yml` (Ubuntu) |
| `test_core.m` | MATLAB and the Python environment above; no server | `test_core` job of the toolbox workflow |
| `test_local_server.m` | MATLAB and a UDA server with HELP and TESTPLUGIN | no |
| `test_mast_server.m` | MATLAB and a MAST server; site-specific | no |

```sh
python -m unittest discover -s source/wrappers/matlab/tests -p "test_*.py"
```

The Python tests do not cover the MATLAB-side conversion; `test_core.m` does.
`get_matlab_batch` uses the default `get_batch` call, so batch failure
behaviour follows pyuda.

```matlab
suite = "source/wrappers/matlab/tests";
assertSuccess(runtests(fullfile(suite, "test_core.m")))
```

For the local server smoke test, set `MATPYUDA_TEST_HOST` and
`MATPYUDA_TEST_PORT` for a UDA server with HELP and TESTPLUGIN enabled.
Optionally set `MATPYUDA_TEST_FILE` to a server-readable text fixture for
BYTES plugin coverage. Run `runtests(fullfile(suite, "test_local_server.m"))`.
The imported MAST server regressions are site-specific. Set
`MATPYUDA_MAST_HOST` and, if it differs from 56565, `MATPYUDA_MAST_PORT`,
then run `runtests(fullfile(suite, "test_mast_server.m"))`.

For an installation smoke test, start outside the checkout with only the
installed paths available. Check the resolved MATLAB and Python packages,
construct a client, and make a request against the local test server.
