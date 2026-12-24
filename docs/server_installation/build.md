---
layout: default
title: Build from source
parent: Server Installation
nav_order: 3
---

# Build the server from source
{:.no_toc}

This page builds the server and the client together on Linux or macOS. For a client only, see
[Client installation]({{ '/client_installation' | relative_url }}). For a ready-made server, use the
[Linux packages]({{ '/server_installation/packages' | relative_url }}).

## Contents
{:.no_toc}
1. TOC
{:toc}

## Requirements

| Needed | Minimum |
|---|---|
| CMake | 3.14 (3.16 to build the tests, which fetch Catch2) |
| C++ compiler | C++17 (GCC 8.5 works; `-lstdc++fs` is added for you) |
| Boost | CMake requires 1.60 (headers; `program_options` for `uda_cli`); tested from 1.66 |
| OpenSSL | 1.1.1 with TLS or OIDC; any release otherwise |
| libxml2, fmt, libtirpc (Linux) | no minimum is checked |

### Tested versions

| Platform | Compiler | CMake | Boost | libxml2 | OpenSSL | Others |
|---|---|---|---|---|---|---|
| Ubuntu 24.04 | GCC 13.3 | 3.28.3 | 1.83.0 | 2.9.14 | 3.0.13 | Cap'n Proto 1.0.1 (`libcapnp-dev`), libcurl 8.5.0 |
| Rocky Linux 8 | GCC 8.5.0 | 3.26.5 | 1.66.0 | 2.9.7 | 1.1.1k | Cap'n Proto 0.7.1, fmt 6.2.1, libcurl 7.61.1 |
| macOS (Apple Silicon) | Apple Clang | 4.2.3 | 1.90.0 | 2.9.13 | 3.6.2 | Cap'n Proto 1.3.0, fmt 12.1.0 |

## 1. Get the source

```sh
git clone https://github.com/ukaea/UDA.git
cd UDA
git checkout 2.10.0     # a release tag; omit to build the default branch
```

Keep the `.git` directory: the build takes the version from `git describe`. A GitHub source archive of a release
tag works too, except that the 2.10.0 archive builds as version 2.9.3.106: use a clone for 2.10.0.

## 2. Install the dependencies

### Ubuntu 24.04

```sh
sudo apt update && sudo apt install -y \
    git cmake build-essential ninja-build pkg-config \
    libboost-dev libboost-program-options-dev libssl-dev libxml2-dev libfmt-dev libtirpc-dev
```

Add `libcurl4-openssl-dev` for `-DENABLE_OIDC_AUTH=ON`, and `capnproto libcapnp-dev` for `-DENABLE_CAPNP=ON`.

### Rocky Linux 8, RHEL 8

```sh
sudo dnf install -y epel-release          # RHEL: see the Linux packages page
sudo dnf group install -y "Development Tools"
sudo dnf install -y cmake git boost-devel openssl-devel libxml2-devel libtirpc-devel fmt-devel
```

Add `libcurl-devel` for `-DENABLE_OIDC_AUTH=ON`, and `capnproto capnproto-devel` for `-DENABLE_CAPNP=ON` (both:
`capnproto` provides the `capnp` tool).

### macOS (Homebrew)

```sh
brew install git cmake ninja pkg-config boost openssl@3 libxml2 fmt
```

Add `capnp` for `-DENABLE_CAPNP=ON`. OIDC uses the system libcurl.

## 3. Configure, build and install

```sh
cmake -G Ninja -B build \
    -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_BUILD_TYPE=Release \
    -DUDA_BUILD_TESTS=OFF \
    -DCMAKE_INSTALL_PREFIX="$HOME/uda"
cmake --build build
cmake --install build
```

- `BUILD_SHARED_LIBS=ON` is required: a build of both client and server stops at configure without it.
- `UDA_BUILD_TESTS=OFF` skips the test programs, which also download Catch2 while CMake configures.
  Leave it on if you want to run the tests ([Development]({{ '/development/tests' | relative_url }})).
- On Rocky/RHEL 8 drop `-G Ninja` unless you have installed `ninja-build`.
- On macOS add `-DOPENSSL_ROOT_DIR=$(brew --prefix openssl@3)` (Homebrew's OpenSSL is not on the default search path).
- Missing header-only libraries (nlohmann/json, and with OIDC jwt-cpp and toml++) are downloaded while CMake
  configures. On a machine without internet access, install them yourself and pass `-DUDA_FETCH_DEPENDENCIES=OFF`.
  Ubuntu 24.04 packages nlohmann/json (`nlohmann-json3-dev`) and toml++ (`libtomlplusplus-dev`) but not jwt-cpp
  (needed from 0.7.2 for OIDC), and Rocky 8 with EPEL packages none of the three at a usable version (EPEL's `json-devel` is
  3.6.1, below the 3.9 CMake looks for), so on those systems supply them from source and point CMake at them. With the
  tests on, Catch2 is still downloaded.
- The default prefix is `/usr/local`, which needs `sudo` to install into. For a system installation with the
  layout the packages use, see [Install layouts]({{ '/cmake#install-layouts' | relative_url }}).

All the options are in [Build options]({{ '/server_installation/build-options' | relative_url }}). The ones most
sites need:

| To get | Add |
|---|---|
| Cap'n Proto serialisation | `-DENABLE_CAPNP=ON` |
| TLS (mutual TLS) | `-DENABLE_TLS=ON` |
| TLS and OIDC bearer tokens | `-DENABLE_OIDC_AUTH=ON` (turns on TLS too) |
| Only the client | `-DCLIENT_ONLY=ON` |

## 4. Check the installation

```sh
export PATH="$HOME/uda/bin:$PATH"
uda_cli --help
```

`uda_cli --help` prints the command-line options. The binaries find their libraries through their install path, so
no `LD_LIBRARY_PATH` is needed. To check the server too, [run it]({{ '/server_installation/running' | relative_url }}) and
send a request with `uda_cli --request "help::help()"`.

The install prefix also holds the Python wrapper sources in `python_installer/`
(see [Python]({{ '/client_installation/python' | relative_url }})), the CMake package and pkg-config files used to
[build your own programs]({{ '/client_installation/consume' | relative_url }}), and the server configuration in `etc/`.

## Troubleshooting

- **Configure fails in CapnProtoConfig's libatomic check** (seen on x86_64 Ubuntu 24.04 by CI). The CI workflow patches
  `/usr/lib/x86_64-linux-gnu/cmake/CapnProto/CapnProtoConfig.cmake`, changing `if (yes)  # WITH_LIBATOMIC` to
  `if (no)  # WITH_LIBATOMIC`, before configuring with `-DENABLE_CAPNP=ON`
  ([`cmake.yml`](https://github.com/ukaea/UDA/blob/main/.github/workflows/cmake.yml)).
- **CMake cannot find a library** installed in a non-standard place: add its prefix to `CMAKE_PREFIX_PATH`.
- **The version reads `0.0.0`.** A clone without tags (a shallow clone, for example) configures with the warning
  "Failed to determine VERSION from git tags" and falls back to `0.0.0`. Run `git fetch --tags` and configure
  again, or use a source archive of a release.
