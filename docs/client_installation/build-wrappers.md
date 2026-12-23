---
layout: default
title: Build the wrappers separately
parent: Client installation
nav_order: 7
---

# Build the C++ and IDL wrappers against an installed client
{:.no_toc}

A normal source build compiles the C++ wrapper with the library. These recipes build a wrapper on its own,
against a client that is already installed, for example one from the Linux packages or a different compiler.
Use wrapper sources from the same UDA release as the installed client, and a compatible toolchain.

## Contents
{:.no_toc}
1. TOC
{:toc}

## C++ wrapper

Run these from a checkout of the UDA source. Point CMake at the core installation and install the wrapper to its own prefix
to avoid overwriting the in-tree wrapper libraries.

```sh
cmake -S source/wrappers/c++ -B build-cxx \
    -DCMAKE_PREFIX_PATH=/path/to/uda \
    -DCMAKE_INSTALL_PREFIX=/path/to/uda-cxx
cmake --build build-cxx
cmake --install build-cxx
```

The standalone build produces a static wrapper. Add `-DBUILD_SHARED_LIBS=ON`
to also build a shared wrapper when the installed core provides
`UDA::client_shared`. The fat C++ wrapper remains an in-tree build.

For downstream builds, add both prefixes to `CMAKE_PREFIX_PATH` and use the
installed wrapper target. It carries the matching core and Boost requirements.

```cmake
find_package(UDACpp CONFIG REQUIRED)
target_link_libraries(my_client PRIVATE UDA::cpp_static)
# Use UDA::cpp_shared if the shared wrapper was installed.
```

Projects that use only `UDA::cpp_shared` can request the `Shared` component
to discover only the shared core client. The `Static` component selects
`UDA::cpp_static`.

The standalone static archive contains only the C++ wrapper objects. Use the
CMake target to link the core archive as well. The legacy `uda-cpp.pc` continues
to describe the in-tree wrapper, whose archive includes the core objects.

## IDL wrapper

The IDL wrapper can be configured separately after the UDA client libraries
have been installed. `CMAKE_PREFIX_PATH` identifies the UDA installation and
`IDL_ROOT` identifies the IDL installation:

```sh
cmake -S source/wrappers/idl -B build-idl \
    -DCMAKE_PREFIX_PATH=<uda-install-dir> \
    -DIDL_ROOT=<idl-install-dir> \
    -DCMAKE_INSTALL_PREFIX=<uda-idl-install-dir>

cmake --build build-idl
cmake --install build-idl
```

The standalone wrapper links the exported `UDA::client_static` target. A fat
IDL client still requires the full in-tree UDA build.

Use the SDK for the target platform and architecture. `FindIDL.cmake` reads
the version from `external/include/idl_export.h` and searches the corresponding
`bin/bin.linux.x86_64`, `bin/bin.darwin.arm64`, `bin/bin.darwin.x86_64`, or
Windows library directory. Configuration and compilation do not start IDL.
On macOS, select a single `CMAKE_OSX_ARCHITECTURES` value when cross-compiling;
the installed UDA client and its dependencies must have the same architecture.
The macOS DLM is installed as `uda.so`, following the vendor's DLM examples.

GNU/Linux builds retain the existing static-libstdc++ workaround. Install the
compiler's static C++ runtime, or set `STDCXX_STATIC` to its `libstdc++.a`.
Apple Clang builds use libc++ instead. Static linkage does not establish
isolation from a C++ runtime already loaded by the interpreter; compatibility
with the deployed IDL host still requires a separate runtime check.

The obsolete `CALLIDAM /TEST` keyword reports an unsupported-operation error;
the core API it previously called no longer exists. Normal requests use the
existing client APIs. Linux DLM links reject unresolved symbols at build time.
