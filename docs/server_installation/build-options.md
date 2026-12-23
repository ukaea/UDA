---
layout: default
title: Build options
parent: Server Installation
nav_order: 4
---

# CMake build options
{:.no_toc}

Pass an option as `-D<NAME>=<VALUE>` when you run `cmake`. The defaults are those in the CMake files. Options
marked *(cache)* are cache variables rather than `option()` switches. How to build is on
[Build from source]({{ '/server_installation/build' | relative_url }}); install directories and package
components are on [CMake reference]({{ '/cmake' | relative_url }}).

## Contents
{:.no_toc}
1. TOC
{:toc}

## What to build

| Option | Default | Description |
|---|---|---|
| `BUILD_SHARED_LIBS` | OFF | Build shared libraries. A build of the client and server together (`CLIENT_ONLY=OFF`, the default) needs `ON`: configuration stops otherwise. |
| `CMAKE_BUILD_TYPE` | empty (CMake's default) | `None`, `Debug`, `Release`, `RelWithDebInfo`, `MinSizeRel`. |
| `CLIENT_ONLY` | OFF | Build only the client. |
| `SERVER_ONLY` | OFF | Build only the server. Cannot be combined with `CLIENT_ONLY`, `NO_WRAPPERS` or `FAT_IDL`. |
| `BUILD_PLUGINS` | unset: `bytes`, `ctortest`, `help`, `legacytest`, `template`, `testplugin`, `uda` | Semicolon-separated list of the plugin directories under `source/plugins` to build. `ctortest` is a test plugin that is never installed. |
| `UDA_LEGACY_PLUGIN_API` | ON | Build `libuda_plugins_legacy`, the deprecated plugin API (to be removed in 3.0). |
| `ENABLE_CAPNP` | OFF | Cap'n Proto serialisation. |
| `LOGGING_BACKEND` | `FILE` | Logging backend, `FILE` or `SYSLOG`. |

## Authentication and security

| Option | Default | Description |
|---|---|---|
| `ENABLE_TLS` | OFF | TLS transport encryption (needs OpenSSL 1.1.1 or later). |
| `ENABLE_OIDC_AUTH` | OFF | OIDC bearer-token authentication. Turns on `ENABLE_TLS`, and needs libcurl, jwt-cpp and toml++. See [Authentication]({{ '/authentication' | relative_url }}). |
| `SSLAUTHENTICATION` | OFF | Legacy name, now the same as `ENABLE_OIDC_AUTH` (TLS plus OIDC). Before 2.10 it meant TLS only: use `ENABLE_TLS` for that. |
| `ENABLE_LANDLOCK` | OFF | Linux only, experimental. Enforce a Landlock filesystem policy in the server; see [Server sandboxing]({{ '/server_sandboxing' | relative_url }}). |

## Wrappers and tools

| Option | Default | Description |
|---|---|---|
| `NO_WRAPPERS` | OFF | Build no client wrappers. This also skips `uda_cli`, which needs the C++ wrapper. |
| `NO_CLI` | OFF | Do not build `uda_cli`. It is also skipped when `NO_WRAPPERS` or `NO_CXX_WRAPPER` is set. |
| `UDA_CLI_BOOST_STATIC` | OFF | Link `uda_cli` with static Boost libraries. |
| `NO_CXX_WRAPPER` | OFF | Do not build the C++ wrapper (this also skips `uda_cli`). |
| `NO_IDL_WRAPPER` | OFF | Do not build the IDL wrapper. It is built only when an IDL installation is found. |
| `FAT_IDL` | OFF | Build the IDL wrapper with the fat client. |
| `NO_JAVA_WRAPPER` | ON | Do not build the Java wrapper. |
| `NO_PYTHON_WRAPPER` | OFF | Do not install the pyuda sources (`python_installer`). |

## Install locations

| Option | Default | Description |
|---|---|---|
| `CMAKE_INSTALL_PREFIX` | CMake's default (`/usr/local` on Unix) | Install path prefix. |
| `UDA_INSTALL_LAYOUT` | `LEGACY` | `LEGACY` keeps everything under the prefix; `SYSTEM` uses GNU system directories and puts configuration under `/etc/uda`. See [Install layouts]({{ '/cmake#install-layouts' | relative_url }}). |
| `UDA_INSTALL_SYSTEMD_UNITDIR` | `lib/systemd/system` | `SYSTEM` layout only. Systemd unit directory, relative to the prefix or absolute. |
| `UDA_INSTALL_TMPFILESDIR` | `lib/tmpfiles.d` | `SYSTEM` layout only. systemd-tmpfiles directory. |
| `UDA_INSTALL_SYSUSERSDIR` | `lib/sysusers.d` | `SYSTEM` layout only. systemd-sysusers directory. |
| `UDA_INSTALL_PKGCONFIG` | ON on Unix, OFF on Windows | Install the pkg-config files. CMake package files are always installed. |
| `UDA_SERVICE_USER` | empty: `uda` for the `SYSTEM` layout, otherwise the user who configures the build | User the installed server services run as. If `$USER` is unset when you configure (containers, CI), set this, or the generated `xinetd.conf` has an empty `user =`. |

## Server defaults written into the configuration

| Option | Default | Description |
|---|---|---|
| `UDA_SERVER_HOST` | `` `hostname` `` | Host name in the server configuration files. |
| `UDA_SERVER_PORT` | 56565 | Port number in the server configuration files. |

## Dependencies and tests

| Option | Default | Description |
|---|---|---|
| `UDA_FETCH_DEPENDENCIES` | ON | Download pinned copies of the header-only dependencies (nlohmann/json, and with OIDC jwt-cpp and toml++) that the system does not provide. `OFF` requires system packages. |
| `UDA_NLOHMANN_JSON_VERSION`, `UDA_JWT_CPP_VERSION`, `UDA_TOMLPLUSPLUS_VERSION` | 3.11.3, v0.7.2, v3.4.0 | Versions fetched when `UDA_FETCH_DEPENDENCIES` is on and the system has none. |
| `UDA_BUILD_TESTS` | ON | Build the tests in `test/`. They fetch Catch2 (which needs CMake 3.16) even with `UDA_FETCH_DEPENDENCIES=OFF`; the package builds in `docker/` turn them off. |
| `UDA_CLIENT_UNIT_TESTS` | OFF | Build the client-side unit tests in a `CLIENT_ONLY` build (also needs `UDA_BUILD_TESTS`). |
| `FAT_TESTS` *(cache)* | OFF | Build the tests that use the fat client (not in `CLIENT_ONLY` builds). |
| `UDA_TEST_TIMEOUT_SCALE` *(cache)* | 1 | Integer multiplier for the timeouts of tests that start a server, for slow builds such as sanitizers. |

## Removed in 2.10

| Option | Effect |
|---|---|
| `ENABLE_SERVER2` | `uda_server2` is not built. `-DENABLE_SERVER2=ON` stops configuration with an error. |
| `NO_MEMCACHE` | Memcached support is disabled. The option stays `ON`; `-DNO_MEMCACHE=OFF` is an error. |

`client2` and `uda_server2` are experimental and unused in production: neither is built or installed, and there
is no option for `client2`. Their sources are still in the tree. `LibMemcached` is not searched for, so the
`uda-*` pkg-config modules and the CMake package name no memcached library.
