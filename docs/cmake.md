# Building and installing UDA with CMake

## Not built in 2.10

`client2` and `uda_server2` (both experimental, unused in production) are not built or installed: there is no option for
`client2`, and `-DENABLE_SERVER2=ON` stops the configure with an error. Memcached support is disabled: `NO_MEMCACHE` stays
`ON` (as before) and `-DNO_MEMCACHE=OFF` is an error; `LibMemcached` is not searched for, so the `uda-*` pkg-config modules and
the CMake package name no memcached library. The sources are still in the tree.

## Install layouts

`UDA_INSTALL_LAYOUT` selects where files are installed.

- `LEGACY` (default): everything is relative to `CMAKE_INSTALL_PREFIX`, for example
  `bin/`, `lib/`, `include/uda/`, `etc/` and `modulefiles/uda/`. Existing sites and
  scripts rely on this layout.
- `SYSTEM`: GNU install directories (`CMAKE_INSTALL_BINDIR`, `CMAKE_INSTALL_LIBDIR`, ...).
  Configuration goes to `${sysconfdir}/uda`, logs to `${localstatedir}/log/uda`, and
  the systemd unit directory is set by `UDA_INSTALL_SYSTEMD_UNITDIR`. Packages use this layout.

Every destination is available as a `UDA_INSTALL_*` variable (see `cmake/UDAInstallDirs.cmake`),
and the `UDA_INSTALL_FULL_*` variables hold absolute paths for templates.

## Install components

| Component        | Contents                                                        |
|------------------|-----------------------------------------------------------------|
| `development`   | Headers, static archives, CMake and pkg-config metadata         |
| `client-runtime` | Shared client, C++ wrapper and serialisation libraries           |
| `server`         | Server executables, shared server library and configuration     |
| `plugins`        | Plugin libraries, shared plugin library and their configuration |
| `tools`          | Command-line tools and the module file                          |

The `development` package depends on `client-runtime` when shared libraries are built.

## Consumers

CMake consumers use the installed package:

```cmake
find_package(UDA CONFIG REQUIRED COMPONENTS Client)   # UDA::client_static, UDA::client_shared
```

`ClientShared` and `ClientStatic` request a single core target. Use the shared component
when the project only links shared libraries so configuration skips the static
client's dependencies. `UDA::client_shared` exists only when `client-runtime` is installed.

The UDA build, and so the Linux packages, installs the C++ wrapper libraries (`libuda_cpp`) and
headers, but no CMake package for them: there is no `UDACpp` package and no `UDA::cpp_*` target in
such an install. A CMake project can get them in one of two ways:

- Build the standalone C++ wrapper against the installed core (see
  [Building the C++ wrapper against an installed client](client_installation.md#building-the-c-wrapper-against-an-installed-client)).
  It installs the `UDACpp` package:

  ```cmake
  find_package(UDACpp CONFIG REQUIRED)                  # UDA::cpp_static, UDA::cpp_shared
  ```

  `UDACpp` offers `Shared` and `Static` components, like the core package. `UDA::cpp_shared`
  exists only if the wrapper was built with `-DBUILD_SHARED_LIBS=ON`. The C++ wrapper package
  requires the same UDA version as the core package.
- Use the installed `libuda_cpp` through the `uda-cpp` pkg-config module, for example with CMake's
  `FindPkgConfig`.

### C++ standard

The C++ wrapper headers need C++17 or later. Below C++17 they stop with an error that says who sets
the standard. Who that is depends on how the wrapper was installed:

- **The UDA build and the Linux packages (deb, rpm)** install the wrapper with pkg-config modules
  only. `uda-cpp` and `uda-fat-cpp` deliberately add no `-std` flag, so that a C++20 project stays on
  C++20, and publish the minimum as a variable instead. Add it to the build line yourself:

  ```sh
  g++ -std=c++$(pkg-config --variable=cxx_std uda-cpp) main.cpp $(pkg-config --cflags --libs uda-cpp)
  ```

  A CMake project that uses these modules sets `CMAKE_CXX_STANDARD` to 17 or later. This matters on
  a compiler whose default is older than C++17, such as GCC 8 on Rocky Linux or RHEL 8; GCC 11 and
  later default to C++17.
- **The standalone C++ wrapper build** installs the `UDACpp` CMake package. Its `UDA::cpp_static` and
  `UDA::cpp_shared` targets require `cxx_std_17`, so a project that links them needs no change.

Non-CMake Unix consumers can use the pkg-config files `uda-client`, `uda-cpp`,
`uda-fat-client`, `uda-fat-cpp` and `uda-plugins` and, in Cap'n Proto builds, `uda-serialisation` (`-shared`)
(`UDA_INSTALL_PKGCONFIG`, on by default).
The plain modules list the link flags of the archives' dependencies (OpenSSL, fmt, libxml2) in `Libs.private`, which
`pkg-config --static` adds; they name no private requirement, so no consumer needs the `.pc` files or headers of those
libraries. The `-shared` variants, such as `uda-client-shared`, carry no private flags. For a static consumer, stage the
development component alone and query the original module name with `pkg-config --static`.

`test/consumer`, `test/pkgconfig` and `test/plugin_consumer` check these interfaces.
`scripts/ci/smoke-installed.sh` runs them against an installed package.

## Standalone plugins

`find_package(UDA CONFIG REQUIRED COMPONENTS Plugin)` provides `UDA::plugins`
and the `uda_plugin()` function. Install the full UDA build with its
`development`, `client-runtime` and `plugins` components. See
[Creating plugins](creating_plugins.md) for an example.

With the SYSTEM install layout the plugin and configuration directories are absolute paths (for example
`/etc/uda/plugins`), whereas the library directory is relative to the install prefix. A plugin project that
installs into the UDA prefix should therefore set `CMAKE_INSTALL_PREFIX` to that prefix, or override
`UDA_PLUGIN_INSTALL_LIBDIR`, `UDA_PLUGIN_INSTALL_CONFIGDIR` and `UDA_PLUGIN_INSTALL_FRAGMENTDIR` explicitly.

## Library names

On Unix, static archives and shared libraries have the usual names: `libuda_client.a` and
`libuda_client.so` (or `.dylib`). The shared libraries carry an ABI version, `UDA_SOVERSION`
(`cmake/UDAInstallDirs.cmake`): the SONAME is `libuda_client.so.2.10` (macOS `libuda_client.2.10.dylib`,
compatibility version 2.10.0), the product version in which the ABI last changed. It changes only when the
ABI does, so applications built against an older ABI are refused by the loader instead of misbehaving.

On Windows a static archive and the import library of a shared library would both be
`*.lib`, so static archives carry a `_static` suffix (`uda_client_static.lib`). The shared
import library is `uda_client.lib` (MSVC) or `libuda_client.a` (MinGW). The DLLs are installed
to `bin/`, next to the executables that load them; their names carry the ABI version
(`uda_client-2.10.dll` with MSVC, `libuda_client-2.10.dll` with MinGW, the only Windows toolchain in UDA's CI), which the
import library records, so a binary built for another ABI does not find the DLL. Link by the import library's name as
before. The dotted name defeats `LoadLibrary`'s automatic `.dll` suffix: a program that loads the library itself must
pass the full file name, `LoadLibrary("uda_client-2.10.dll")`, not `"uda_client-2.10"`.

## Export macros

`clientserver/export.h` defines `LIBRARY_API` for the core libraries, and
`wrappers/c++/export.hpp` defines `UDA_CXX_API` for the C++ wrapper. Both are described in
their headers.
