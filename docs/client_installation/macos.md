---
layout: default
title: Build on macOS
parent: Client installation
nav_order: 3
---

# Build the client on macOS
{:.no_toc}

This builds the client library, the C++ wrapper and `uda_cli` with Homebrew dependencies. The steps are for Apple Silicon
with Apple Clang. To build the server as well,
see [Build the server from source]({{ '/server_installation/build' | relative_url }}).

## 1. Install the dependencies

```sh
brew install git cmake ninja pkg-config boost openssl@3 libxml2 fmt
```

Add `capnp` for `-DENABLE_CAPNP=ON`. OIDC (`-DENABLE_OIDC_AUTH=ON`) uses the system libcurl.

## 2. Get the source, build and install

```sh
git clone https://github.com/ukaea/UDA.git
cd UDA
git checkout 2.10.0     # a release tag; omit to build the default branch

cmake -G Ninja -B build \
    -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_BUILD_TYPE=Release \
    -DCLIENT_ONLY=ON \
    -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" \
    -DCMAKE_INSTALL_PREFIX="$HOME/uda"
cmake --build build
cmake --install build
```

## 3. Check it

```sh
"$HOME/uda/bin/uda_cli" --help
"$HOME/uda/bin/uda_cli" --host <server> --port 56565 --request "help::help()"
```

The first command needs no server. The second prints the server's `HELP` plugin functions.

## Next

- Python: [install pyuda from the sources you just built]({{ '/client_installation/python#build-from-the-installed-sources' | relative_url }}), or `pip install pyuda`.
- C or C++: [link your program against the installation]({{ '/client_installation/consume' | relative_url }}).
