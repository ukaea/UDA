---
layout: default
title: Python (pip)
parent: Client installation
nav_order: 1
---

# Install the Python client (pyuda)
{:.no_toc}

## Contents
{:.no_toc}
1. TOC
{:toc}

## From PyPI

```sh
# Ubuntu: sudo apt install python3-venv python3-pip
python3 -m venv venv
source venv/bin/activate
python -m pip install --upgrade pip
python -m pip install pyuda
```

To pin a release, name it: `python -m pip install pyuda==2.10.0`.

pyuda needs Python 3.8 or later. pip also installs its dependencies (`numpy`, `six` and `progress`). Wheels
for tagged releases are built for Linux (x86_64 and aarch64), macOS (Intel and Apple Silicon) and Windows
(AMD64), so no compiler is needed. The macOS wheels need macOS 13 or later on Intel and 14 or later on Apple
Silicon. PyPI carries wheels only, no source distribution, so on another platform pip finds no matching
distribution: build from [the installed sources](#build-from-the-installed-sources) below. The latest pyuda on PyPI may
lag the newest release tag.

Releases 2.7.6 to 2.8.1 are on PyPI under the older project name
[uda](https://pypi.org/project/uda/); from 2.9.0 the project is `pyuda`.

## Test a release candidate

Release candidates (`2.10.1rc1`) and development builds are published on
[TestPyPI](https://test.pypi.org/project/pyuda/#history), not on PyPI. Use a separate virtual environment, and name the
exact version from that page:

```sh
python -m pip install --pre \
    --index-url https://test.pypi.org/simple/ \
    --extra-index-url https://pypi.org/simple/ \
    pyuda==<version>
```

PyPI is the extra index because the dependencies are there. With two indexes pip takes the newest match from either, so
without an exact version you may not get the build you meant to test. The same applies to the dependencies, and anyone can
upload to TestPyPI. To take only pyuda from it, install the dependencies from PyPI first:

```sh
python -m pip install numpy six progress
python -m pip install --no-deps --index-url https://test.pypi.org/simple/ pyuda==<version>
```

`python -c 'import pyuda; print(pyuda.__version__)'` then prints the version you asked for. Return to the release with
`python -m pip install --force-reinstall pyuda`.

## Check that it works

```sh
python -c 'import pyuda; print(pyuda.__version__)'
```

This loads the client library and needs no server. To send a request, set the server and port, then
read the `HELP` plugin's function list:

```python
import pyuda

pyuda.Client.server = "uda.example.org"   # your server
pyuda.Client.port = 56565                 # or the server's port
client = pyuda.Client()
print(client.get("help::help()", ""))
```

`client.get(signal, source)` is the general call; see [Using the UDA client]({{ '/client_usage' | relative_url }})
and the [Python wrapper]({{ '/wrappers/python' | relative_url }}).

## Build from the installed sources

A source build of UDA (see [Build on Linux]({{ '/client_installation/linux' | relative_url }}),
[macOS]({{ '/client_installation/macos' | relative_url }}) or
[Windows]({{ '/client_installation/windows' | relative_url }})) installs the pyuda sources, and `pip` compiles
the Cython extension against the library you built. The sources are in `python_installer` under the install
prefix (`share/uda/python_installer` with `-DUDA_INSTALL_LAYOUT=SYSTEM`).

```sh
python3 -m venv venv
source venv/bin/activate
python -m pip install --upgrade pip
python -m pip install <uda-install-dir>/python_installer
python -c 'import pyuda; print(pyuda.__version__)'
```

You need the Python development headers and venv support (`python3-dev python3-venv` on Ubuntu, `python3.11-devel` on Rocky Linux 8) and
a compiler. Rocky Linux 8 and RHEL 8 default to Python 3.6, which is too old: install a newer one such as
`python3.11` and create the virtual environment with `python3.11 -m venv venv`.
