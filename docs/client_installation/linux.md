---
layout: default
title: Build on Linux
parent: Client installation
nav_order: 2
---

# Build the client on Linux
{:.no_toc}

This builds the client library, the C++ wrapper and the `uda_cli` command-line tool. The steps are for Ubuntu 24.04
and Rocky Linux 8. To build the server as well, see
[Build the server from source]({{ '/server_installation/build' | relative_url }}).

## Contents
{:.no_toc}
1. TOC
{:toc}

## 1. Install the dependencies

Ubuntu 24.04:

```sh
sudo apt update && sudo apt install -y \
    git cmake build-essential ninja-build pkg-config \
    libboost-dev libboost-program-options-dev libssl-dev libxml2-dev libfmt-dev libtirpc-dev
```

Rocky Linux 8 (RHEL 8 is expected to match but is untested):

```sh
sudo dnf install -y epel-release          # RHEL: see the Linux packages page
sudo dnf group install -y "Development Tools"
sudo dnf install -y cmake git boost-devel openssl-devel libxml2-devel libtirpc-devel fmt-devel
```

Add these only for the features that need them:

| Feature | Option | Ubuntu | Rocky/RHEL 8 |
|---|---|---|---|
| Cap'n Proto serialisation | `-DENABLE_CAPNP=ON` | `capnproto libcapnp-dev` | `capnproto capnproto-devel` |
| OIDC bearer tokens | `-DENABLE_OIDC_AUTH=ON` | `libcurl4-openssl-dev` | `libcurl-devel` |

TLS alone (`-DENABLE_TLS=ON`) needs only OpenSSL 1.1.1 or later, which both distributions provide.

## 2. Get the source

```sh
git clone https://github.com/ukaea/UDA.git
cd UDA
git checkout 2.10.0     # a release tag; omit to build the default branch
```

## 3. Build and install

```sh
cmake -G Ninja -B build \
    -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_BUILD_TYPE=Release \
    -DCLIENT_ONLY=ON \
    -DCMAKE_INSTALL_PREFIX="$HOME/uda"
cmake --build build
cmake --install build
```

On Rocky/RHEL 8 leave out `-G Ninja` unless you installed `ninja-build`. Add the options from the table above
for the features you need. The build downloads nlohmann/json (and, with OIDC, jwt-cpp and toml++) unless they
are installed; see [Build options]({{ '/server_installation/build-options' | relative_url }}).

## 4. Check it

```sh
"$HOME/uda/bin/uda_cli" --help
"$HOME/uda/bin/uda_cli" --host <server> --port 56565 --request "help::help()"
```

The first command needs no server. The second prints the server's `HELP` plugin functions.

## Next

- Python: [install pyuda from the sources you just built]({{ '/client_installation/python#build-from-the-installed-sources' | relative_url }}).
- C or C++: [link your program against the installation]({{ '/client_installation/consume' | relative_url }}).
