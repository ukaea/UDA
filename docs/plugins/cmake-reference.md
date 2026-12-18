---
layout: default
title: uda_plugin() and linking
parent: Creating a UDA plugin
nav_order: 6
---

# uda_plugin() and linking

```cmake
find_package(UDA CONFIG REQUIRED COMPONENTS Plugin)    # CMAKE_PREFIX_PATH = the UDA prefix

uda_plugin(
  NAME DEMO
  LIBNAME demo_plugin
  ENTRY_FUNC demoPlugin
  INTERFACE_VERSION 2
  SOURCES demo.cpp
  DESCRIPTION "Demo out-of-tree UDA plugin"
  EXAMPLE "DEMO::add(a=1,b=2)"
)
```


## Arguments

`NAME`, `LIBNAME`, `ENTRY_FUNC` and `SOURCES` are required (`cmake/plugins.cmake`).

| Argument | Meaning |
|---|---|
| `NAME` | the plugin name in the registration line. Must not be a keyword of `uda_plugin()` itself, such as `EXAMPLE` or `TYPE` |
| `EXTRA_NAMES` | further names registered for the same library and entry function |
| `LIBNAME` | the target; the file is `lib<LIBNAME>.so` / `.dylib` / `.dll` |
| `ENTRY_FUNC` | the entry function (`extern "C"`, marked `UDA_PLUGIN_API`) |
| `INTERFACE_VERSION` | 1 (default) or 2: written to the registration line and defined in the code as `UDA_PLUGIN_REGISTERED_INTERFACE_VERSION` |
| `DESCRIPTION`, `EXAMPLE` | the last two registration fields |
| `TYPE` | `function` (default), `file` or `server`; `EXTENSION` sets field 5 (default `*`) |
| `VERSION` | library version (default `0.0.0`) |
| `LINK_CLIENT` | also link the client library (`UDA::client_shared`), for a plugin that makes its own UDA requests |
| `LEGACY_API` | link `UDA::plugins_legacy`: the plugin uses the [deprecated plugin API]({{ '/plugins/migrating/' | relative_url }}) |
| `EXTRA_LINK_LIBS`, `EXTRA_LINK_DIRS`, `EXTRA_INCLUDE_DIRS`, `EXTRA_DEFINITIONS` | your own dependencies |
| `CONFIG_FILE` | a `<file>.in` template in the calling directory, configured and installed to `UDA_PLUGIN_INSTALL_FRAGMENTDIR` |
| `EXTRA_INSTALL_FILES` | more files to install into the plugin configuration directory |
| `NO_INSTALL` | build only (a plugin that exists to be tested): not installed, not registered. Cannot be combined with `EXTRA_INSTALL_FILES` or `CONFIG_FILE` |
| `TEST_PLUGIN` | source-tree option: installed but registered only in `udaPlugins.test.conf` |

The `plugins` install component puts the library in `UDA_PLUGIN_INSTALL_LIBDIR` and `udaPlugins_<NAME>.conf` in
`UDA_PLUGIN_INSTALL_CONFIGDIR`; define either variable before `find_package` to use another layout.
`uda_plugin()` marks the plugin with the ABI stamp and, on GNU compilers on Linux, links with `-Wl,-z,defs` so unresolved
symbols fail the build and not the server's load.

## What a plugin links

A plugin built with `uda_plugin()` links only `libuda_plugins` (target `UDA::plugins`), which includes the shared
helpers. It has no error stack or logger of its own and does not link the client or the server, so plugins report only
through the plugin interface. Plugins must not link `libuda_server`.

With `LINK_CLIENT` it also links the client. It must still report through its interface
([Errors]({{ '/plugins/errors-and-logging/' | relative_url }}#plugins-that-are-also-clients)).

## Without CMake

pkg-config gives the include path and libraries (set `PKG_CONFIG_PATH` to `$UDA_PREFIX/lib/pkgconfig`, or `<libdir>/pkgconfig` where the layout uses another library directory, such as `lib/x86_64-linux-gnu` on Debian and Ubuntu):

```sh
c++ -std=c++17 -shared -fPIC -DSERVERBUILD -DUDA_PLUGIN_REGISTERED_INTERFACE_VERSION=2 -DUDA_NO_LEGACY_PLUGIN_API -DA64 \
    $(pkg-config --cflags uda-plugins) demo.cpp $(pkg-config --libs uda-plugins) -o libdemo_plugin.so      # .dylib on macOS
```

The result carries the ABI stamp: `nm -gU libdemo_plugin.dylib` shows `_udaPluginAbiVersion` on macOS, and `nm -D --defined-only libdemo_plugin.so` shows `udaPluginAbiVersion` on Linux. `uda-plugins` requires
`uda-client`, so the same line serves a plugin that uses the client API. Until 3.0 it also links
`libuda_plugins_legacy` (see [migrating]({{ '/plugins/migrating/' | relative_url }})). Write the registration line yourself
([Registering a plugin]({{ '/plugins/registration/' | relative_url }})). On Windows UDA provides no pkg-config metadata; link
`uda_plugins_legacy.lib` explicitly if the plugin uses the deprecated API.
