---
layout: default
title: CMake reference
parent: UDA Development
nav_order: 4
---

# CMake reference
{:.no_toc}

How UDA installs itself and how other projects consume an installed UDA. For the list of build options, see
[Build options]({{ '/server_installation/build-options' | relative_url }}).

## Contents
{:.no_toc}
1. TOC
{:toc}

## Install layouts

`UDA_INSTALL_LAYOUT` selects where files are installed.

- `LEGACY` (default): everything is relative to `CMAKE_INSTALL_PREFIX`, for example
  `bin/`, `lib/`, `include/uda/`, `etc/` and `modulefiles/uda/`. Existing sites and
  scripts rely on this layout. Logs and the xinetd pid file go in `etc/`.
- `SYSTEM`: GNU install directories (`CMAKE_INSTALL_BINDIR`, `CMAKE_INSTALL_LIBDIR`, ...).
  Configuration goes to `${sysconfdir}/uda`, logs to `${localstatedir}/log/uda`, and
  the systemd unit directory is set by `UDA_INSTALL_SYSTEMD_UNITDIR`. Packages use this layout.

For a system installation, or a staged RPM/DEB filesystem, select the system layout explicitly:

```sh
cmake -B build \
    -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DUDA_INSTALL_LAYOUT=SYSTEM \
    -DCMAKE_BUILD_TYPE=Release
```

With prefix `/usr`, configuration is under `/etc/uda`, scripts under `/usr/libexec/uda`, and logs under
`/var/log/uda`. The runtime directory follows GNUInstallDirs' `CMAKE_INSTALL_RUNSTATEDIR`.
Selecting the layout only controls install destinations: it does not select a package generator or change
the build workflow.

Every destination is available as a `UDA_INSTALL_*` variable (see `cmake/UDAInstallDirs.cmake`),
and the `UDA_INSTALL_FULL_*` variables hold absolute paths for templates.

### The SYSTEM layout in detail

- `SYSTEM` honours `CMAKE_INSTALL_LIBDIR` (including `lib64` and multiarch paths). Systemd units use the
  separate `UDA_INSTALL_SYSTEMD_UNITDIR`, `lib/systemd/system` relative to the prefix by default; set it to an
  absolute or prefix-relative path if a distribution needs another location. The plugin helper accepts
  `--config-dir` to override its configured plugin configuration directory.
- **Service user.** The services run as `UDA_SERVICE_USER`. For `SYSTEM` the default is a dedicated `uda` system
  user, which the DEB and RPM packages create on install from a systemd-sysusers entry
  (`UDA_INSTALL_SYSUSERSDIR`, default `lib/sysusers.d/uda.conf`; removing the package leaves the user in
  place). Run `systemd-sysusers uda.conf` after a plain `cmake --install`. Set `UDA_SERVICE_USER` to run as an
  existing user instead; nothing is created then. Other layouts default to the user who configures the build.
- **Log and runtime directories.** On Linux, `SYSTEM` also installs a systemd-tmpfiles entry
  (`UDA_INSTALL_TMPFILESDIR`, default `lib/tmpfiles.d/uda.conf`) that creates them, owned by the service user;
  the DEB and RPM packages apply it on install. Run `systemd-tmpfiles --create uda.conf` after a plain
  `cmake --install`.
- **TLS key.** The server reads its configuration, certificates and TLS private key as the service user: give
  it the key (`chown root:uda`, mode `0640`, and its directory `root:uda`, `0750`), as described in
  [authentication deployment]({{ '/authentication-deployment' | relative_url }}).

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
  [Build the C++ wrapper against an installed client]({{ '/client_installation/build-wrappers' | relative_url }})).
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

### pkg-config

The CMake package is the interface for new projects; the pkg-config modules are kept for existing integrations.
Non-CMake Unix consumers can use them: `uda-client`, `uda-cpp`, `uda-fat-client`,
`uda-fat-cpp` and `uda-plugins` and, in Cap'n Proto builds, `uda-serialisation`, each with a `-shared`
variant. Only modules whose libraries are built are installed. `UDA_INSTALL_PKGCONFIG` is `ON` by default on
Unix and `OFF` on Windows, where the CMake package is the supported interface; configure with
`-DUDA_INSTALL_PKGCONFIG=OFF` to omit the modules on Unix. This does not affect the CMake package.

```sh
export PKG_CONFIG_PATH=/path/to/uda/lib/pkgconfig
pkg-config --cflags --libs uda-client-shared
pkg-config --static --cflags --libs uda-client
```

- Use the installation's actual library directory (for example `lib64` or a multiarch directory) in
  `PKG_CONFIG_PATH`. The prefix is computed relative to the `.pc` files, so a prefix-local installation can be moved.
- The plain modules list the link flags of the static archives' dependencies (OpenSSL, fmt, libxml2) as
  `Libs.private`, which `--static` adds. They name no private requirement, so a consumer needs neither the
  `.pc` files nor the headers of those libraries. They do require the package that provides the public RPC
  headers (libtirpc, where used).
- The `-shared` modules carry no private flags at all: query those for a shared build.
- `--static` does not force the linker to use an archive if shared libraries are also installed. Use a C++
  linker driver for static UDA clients, including callers written in C, because the implementation uses C++.
- C++ wrapper consumers also need Boost headers in their toolchain's include search path.
- For a static consumer, stage the `development` component alone and query the original module name with
  `pkg-config --static`.

`test/consumer`, `test/pkgconfig` and `test/plugin_consumer` check these interfaces.
`scripts/ci/smoke-installed.sh` runs them against an installed package.

## Standalone plugins

`find_package(UDA CONFIG REQUIRED COMPONENTS Plugin)` provides `UDA::plugins`
and the `uda_plugin()` function. Install the full UDA build with its
`development`, `client-runtime` and `plugins` components. See
[Creating plugins]({{ '/creating_plugins' | relative_url }}) for an example.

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
(`uda_client-2.10.dll` with MSVC, `libuda_client-2.10.dll` with MinGW, the two Windows toolchains in UDA's CI), which the
import library records, so a binary built for another ABI does not find the DLL. Link by the import library's name as
before. The dotted name defeats `LoadLibrary`'s automatic `.dll` suffix: a program that loads the library itself must
pass the full file name, `LoadLibrary("uda_client-2.10.dll")`, not `"uda_client-2.10"`.

## Export macros

`clientserver/export.h` defines `LIBRARY_API` for the core libraries, and
`wrappers/c++/export.hpp` defines `UDA_CXX_API` for the C++ wrapper. Both are described in
their headers.
