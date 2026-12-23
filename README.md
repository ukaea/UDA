# Universal Data Access (UDA)

![Build Workflow](https://github.com/ukaea/UDA/actions/workflows/cmake.yml/badge.svg)
[![DOI](https://zenodo.org/badge/534629249.svg)](https://doi.org/10.5281/zenodo.7750746)

UDA is a plugin-driven data access system. A **client** library (with C, C++, Python and IDL interfaces)
asks a **server** for data by name; the server loads **plugins** that read the underlying data stores and
returns the result in one common form.

UDA runs either as a thin client talking to a remote server, or as a fat client, where the client and the
plugins run together in the local process.

Full documentation: <https://ukaea.github.io/UDA/>

## Get the client

The quickest route is the Python wrapper, [pyuda](https://pypi.org/project/pyuda/), which ships binary
wheels for Linux, macOS and Windows:

```sh
# Ubuntu: sudo apt install python3-venv python3-pip
python3 -m venv venv
source venv/bin/activate
python -m pip install pyuda
```

```python
import pyuda

pyuda.Client.server = "uda.example.org"   # your UDA server
pyuda.Client.port = 56565
client = pyuda.Client()
result = client.get("help::help()", "")
```

For the C or C++ libraries, `uda_cli`, or a platform without a wheel, build from source (below) or see
[Client installation](https://ukaea.github.io/UDA/client_installation/).

## Get the server

Release pages carry a `.deb` (Ubuntu 24.04) and an `.rpm` (Rocky Linux 8 / RHEL 8) holding the server,
client, plugins and configuration: <https://github.com/ukaea/UDA/releases>. See
[Server installation](https://ukaea.github.io/UDA/server_installation/) for installing, running and
configuring it.

## Build from source

Linux and macOS build the server and client together; Windows builds the client only.
The commands below are for Ubuntu 24.04; the documentation has Rocky/RHEL 8, macOS and Windows.

```sh
sudo apt update && sudo apt install -y \
    git cmake build-essential ninja-build pkg-config \
    libboost-dev libboost-program-options-dev libssl-dev libxml2-dev libfmt-dev libtirpc-dev

git clone https://github.com/ukaea/UDA.git
cd UDA
git checkout 2.10.0          # a release tag; omit to build the default branch

cmake -G Ninja -B build \
    -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_BUILD_TYPE=Release \
    -DUDA_BUILD_TESTS=OFF \
    -DCMAKE_INSTALL_PREFIX="$HOME/uda"
cmake --build build
cmake --install build

"$HOME/uda/bin/uda_cli" --help
```

Keep the `.git` directory: the build takes its version from `git describe`. A GitHub source archive of a
release tag also works (for 2.10.0 use a clone: its archive builds as version 2.9.3.106).

### Dependencies

You need CMake 3.14 or later, a C++17 compiler (MSVC builds use C++20), Boost (CMake requires 1.60; tested from
1.66), OpenSSL, libxml2, fmt and, on Linux, libtirpc. Cap'n Proto, libcurl (for OIDC) and the header-only
nlohmann/json, jwt-cpp and toml++ (downloaded at configure time if not installed) are optional or fetched. The
package names for Ubuntu, Rocky/RHEL 8 and macOS, the tested versions and the options (`-DCLIENT_ONLY=ON`,
`-DENABLE_TLS=ON`, `-DENABLE_OIDC_AUTH=ON`, `-DENABLE_CAPNP=ON` ...) are in
[Build from source](https://ukaea.github.io/UDA/server_installation/build/) and
[Build options](https://ukaea.github.io/UDA/server_installation/build-options/); the client-only build is in
[Client installation](https://ukaea.github.io/UDA/client_installation/). Installing pyuda from the built sources also
needs Python 3.8 or later. The build steps CI runs are in
[`.github/workflows/cmake.yml`](.github/workflows/cmake.yml).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and the
[development guide](https://ukaea.github.io/UDA/development/).

## Licence

UDA is licensed under the Apache 2.0 licence. See [LICENCE.txt](LICENCE.txt).

## Citing UDA

Cite the Zenodo record: <https://doi.org/10.5281/zenodo.7750746>.

## Events and training

Slide packs with hands-on exercises from the UDA workshop delivered at ITER in 2023 cover working with
UDA, especially in the context of the ITER Modelling and Analysis Suite (IMAS):
<https://indico.iter.org/event/81/>.
