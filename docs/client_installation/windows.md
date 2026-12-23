---
layout: default
title: Build on Windows
parent: Client installation
nav_order: 4
---

# Build the client on Windows
{:.no_toc}

Only the client runs on Windows. For Python, use the [pip wheels]({{ '/client_installation/python' | relative_url }})
instead of building. This page is for the C library. It follows the steps CI runs: MSVC in
[`build_wheels.yml`](https://github.com/ukaea/UDA/blob/main/.github/workflows/build_wheels.yml) and MinGW in
[`cmake.yml`](https://github.com/ukaea/UDA/blob/main/.github/workflows/cmake.yml). Both use
[vcpkg](https://vcpkg.io) for the dependencies, installed at `C:/vcpkg` on the CI runners: adjust the paths
to your vcpkg.

The vcpkg package lists below are the ones CI installs.

Both builds need the XDR/RPC library that UDA bundles in `extlib/`, built first.

## Contents
{:.no_toc}
1. TOC
{:toc}

## MSVC

Run these in PowerShell from the UDA source directory, in a Visual Studio developer environment.

```powershell
# 1. Dependencies
vcpkg install --triplet x64-windows-static-md `
    libxml2 capnproto boost-program-options boost-format boost-algorithm boost-multi-array `
    openssl dlfcn-win32 spdlog "curl[openssl]"

# 2. The bundled XDR library
cmake -Bextlib/build ./extlib `
    -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
    -DVCPKG_TARGET_TRIPLET="x64-windows-static-md" `
    -DVCPKG_HOST_TRIPLET="x64-windows-static-md" `
    -DCMAKE_GENERATOR_PLATFORM=x64 `
    -DBUILD_SHARED_LIBS=OFF
cmake --build extlib/build --config Release
cmake --install extlib/build --prefix extlib/install

# 3. UDA
$Env:XDR_ROOT = 'extlib/install'
$Env:CMAKE_PREFIX_PATH = 'C:/vcpkg/installed/x64-windows-static-md'
$Env:Boost_DIR = 'C:/vcpkg/installed/x64-windows-static-md/share/boost'
$Env:LibXml2_DIR = 'C:/vcpkg/installed/x64-windows-static-md/share/libxml2'
$Env:CapnProto_DIR = 'C:/vcpkg/installed/x64-windows-static-md/share/capnproto'
$Env:fmt_DIR = 'C:/vcpkg/installed/x64-windows-static-md/share/fmt'

cmake -Bbuild . `
    -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
    -DVCPKG_TARGET_TRIPLET="x64-windows-static-md" `
    -DVCPKG_HOST_TRIPLET="x64-windows-static-md" `
    -DCMAKE_GENERATOR_PLATFORM=x64 `
    -DBUILD_SHARED_LIBS=ON `
    -DENABLE_OIDC_AUTH=ON `
    -DCLIENT_ONLY=ON `
    -DENABLE_CAPNP=ON `
    -DNO_JAVA_WRAPPER=ON `
    -DNO_CXX_WRAPPER=ON `
    -DNO_IDL_WRAPPER=ON `
    -DNO_CLI=ON `
    -DCMAKE_INSTALL_PREFIX=install
cmake --build build -j --config Release
cmake --install build --config Release
```

This builds the C client library and the pyuda sources only: the CI wheel build turns off the C++ and IDL
wrappers and `uda_cli` for MSVC. The DLLs are installed to `install/bin` and their import libraries to
`install/lib`.

## MinGW

Run these in Git Bash, with MinGW-w64 on the `PATH`.

```sh
# 1. Dependencies
vcpkg install --triplet x64-mingw-static \
    libxml2 capnproto boost-program-options boost-format boost-algorithm boost-multi-array \
    openssl dlfcn-win32 spdlog liblzma "curl[openssl]" zlib

# 2. The bundled XDR library
cd extlib
cmake -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -B build -G "MinGW Makefiles" .
cmake --build build
cmake --install build --prefix install
cd ..

# 3. UDA
XDR_ROOT=extlib/install cmake -G "MinGW Makefiles" -B build \
    -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake \
    -DVCPKG_TARGET_TRIPLET=x64-mingw-static \
    -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_BUILD_TYPE=Release \
    -DENABLE_OIDC_AUTH=ON \
    -DCLIENT_ONLY=ON \
    -DENABLE_CAPNP=ON \
    -DZLIB_USE_STATIC_LIBS=ON \
    -DCMAKE_INSTALL_PREFIX="$(pwd -W)/uda_install"
cmake --build build --config Release
cmake --install build --config Release
```

This build includes the C++ wrapper and `uda_cli`. CI runs it with TLS and OIDC on and off, and with Cap'n Proto
on and off; leave out `-DENABLE_OIDC_AUTH=ON` and `-DENABLE_CAPNP=ON` for a smaller build.

## Use the result

Run programs from a directory that has `bin/` on the `PATH` so that they find the DLLs (including
`libxdr.dll`). To link your own program, use the CMake package: pkg-config files are not installed on
Windows. See [Use the installed client]({{ '/client_installation/consume' | relative_url }}).
