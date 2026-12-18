---
layout: default
title: Use the installed client
parent: Client installation
nav_order: 6
---

# Build your own program against an installed client
{:.no_toc}

After a source build, the install prefix holds the headers, the libraries and the metadata that CMake and
pkg-config read. A build of the client only is enough. Below, `/path/to/uda` is your install prefix.

## Contents
{:.no_toc}
1. TOC
{:toc}

## CMake

```cmake
cmake_minimum_required(VERSION 3.14)
project(my_client CXX)

find_package(UDA CONFIG REQUIRED COMPONENTS ClientShared)
add_executable(my_client main.cpp)
target_link_libraries(my_client PRIVATE UDA::client_shared)
```

```cpp
// main.cpp
#include <client/udaClient.h>
#include <cstdio>

int main() {
    std::puts(getUdaBuildVersion());   // no server connection needed
    return 0;
}
```

```sh
cmake -B build -DCMAKE_PREFIX_PATH=/path/to/uda
cmake --build build
./build/my_client
```

`CMAKE_PREFIX_PATH` (or `UDA_DIR`, the directory holding `UDAConfig.cmake`) tells CMake where UDA is. The program
prints the UDA version it was built against. The installed headers and library dependencies come with the
target.

| Component | Gives you |
|---|---|
| `ClientShared` | `UDA::client_shared` (installed only by a shared build) |
| `ClientStatic` | `UDA::client_static` |
| `Client` | both, when both are installed |
| `Plugin` | `UDA::plugins` and `uda_plugin()`, for [writing plugins]({{ '/creating_plugins' | relative_url }}) |

Use the shared component if your project only links shared libraries: configuration then skips the static
client's dependencies. Dependencies must be installed for the same platform and toolchain as your project.
Use the CMake package for new projects; it is the supported interface on Windows. The pkg-config modules are kept
for existing integrations.

## The C++ wrapper

A UDA build installs the C++ wrapper (`libuda_cpp` and its headers) with pkg-config modules but no CMake package.
To use it from CMake, either [build the standalone wrapper]({{ '/client_installation/build-wrappers' | relative_url }}),
which provides `UDA::cpp_static` and `UDA::cpp_shared`, or use pkg-config as below.

## pkg-config

```sh
export PKG_CONFIG_PATH=/path/to/uda/lib/pkgconfig
g++ -std=c++17 -o my_client main.cpp $(pkg-config --cflags --libs uda-cpp) -Wl,-rpath,/path/to/uda/lib
```

```cpp
// main.cpp
#include <UDA.hpp>
#include <iostream>

int main() {
    uda::Client::setServerHostName("uda.example.org");
    uda::Client::setServerPort(56565);
    try {
        uda::Client client;
        const uda::Result& result = client.get("help::help()", "");
        std::cout << "error code: " << result.errorCode() << std::endl;
    } catch (const uda::UDAException& ex) {   // for example, no server reachable
        std::cerr << "UDA error: " << ex.what() << std::endl;
        return 1;
    }
}
```

- The C++ wrapper headers need C++17 or later. The `uda-cpp` module adds no `-std` flag, so a compiler whose
  default is older, such as GCC 8 on Rocky Linux 8, needs one: `-std=c++$(pkg-config --variable=cxx_std uda-cpp)`.
- `-Wl,-rpath,...` lets the program find `libuda_cpp` at run time. Without it, put `/path/to/uda/lib` in
  `LD_LIBRARY_PATH` (`DYLD_LIBRARY_PATH` on macOS).
- Use your installation's actual library directory, for example `lib64`, in `PKG_CONFIG_PATH`.
- The modules are `uda-client`, `uda-cpp`, `uda-fat-client`, `uda-fat-cpp` and `uda-plugins` (and
  `uda-serialisation` with Cap'n Proto), each with a `-shared` variant. Details, including static linking, are in the
  [CMake reference]({{ '/cmake#pkg-config' | relative_url }}).
