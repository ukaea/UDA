---
layout: default
title: Creating a UDA plugin
nav_order: 8
has_children: true
---

# Creating a UDA plugin

A UDA plugin is a shared library the server loads to provide extra functions. A client calls them by plugin name,
function and arguments, and the plugin returns a `DATA_BLOCK`:

```
DEMO::add(a=2,b=40)        →  42
DEMO::ramp(n=4)            →  [0, 0.5, 1, 1.5]
```

The plugin that serves those two calls is about 50 lines: see [Your first plugin]({{ '/plugins/quickstart/' | relative_url }}).

## The entry function

A plugin may be written in any language that builds a shared library, but must export one C function that the server
calls for every request to the plugin. Its name is set in the registration line.

```cpp
extern "C" UDA_PLUGIN_API int demoPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface);
```

The function reads the request from `plugin_interface->request_data`, puts the result in
`plugin_interface->data_block`, and returns `0` for success. A non-zero return is an error, and the error records on
`plugin_interface->error_stack` go to the client. `IDAM_PLUGIN_INTERFACE` is defined in
`plugins/pluginStructs.h`, and the helper functions are in `plugins/udaPlugin.h`; both are installed with UDA.

| Step | Where |
|---|---|
| Write the entry function, build and register it | [Your first plugin]({{ '/plugins/quickstart/' | relative_url }}) |
| Start a server and call the plugin | [Run and call the plugin]({{ '/plugins/run-and-call/' | relative_url }}) |
| Read arguments, return scalars, arrays and strings | [Arguments and returning data]({{ '/plugins/arguments-and-data/' | relative_url }}) |
| Report errors, log, call other plugins | [Errors, logging and calling other plugins]({{ '/plugins/errors-and-logging/' | relative_url }}) |
| The registration line, interface versions, lazy loading | [Registering a plugin]({{ '/plugins/registration/' | relative_url }}) |
| `uda_plugin()`, linking, pkg-config | [uda_plugin() and linking]({{ '/plugins/cmake-reference/' | relative_url }}) |
| Rebuild for 2.10, leave the deprecated API | [Migrating a plugin to 2.10]({{ '/plugins/migrating/' | relative_url }}) |
| It does not load or does not answer | [Troubleshooting plugins]({{ '/plugins/troubleshooting/' | relative_url }}) |

## Interface versions and the ABI stamp

Two numbers decide whether a server will run a plugin.

* **Interface version** (1 or 2): which fields of `IDAM_PLUGIN_INTERFACE` the plugin may read. Version 2 adds verified
  claims and host logging. It is set per plugin in the registration line
  ([details]({{ '/plugins/registration/' | relative_url }}#interface-version)).
* **ABI stamp** (`udaPluginAbiVersion`): the layout of the structures the plugin shares with the server. The server
  loads only a library whose stamp is that of its own release, because a plugin built for another layout would corrupt
  the server's memory. Including `plugins/pluginStructs.h` (which `plugins/udaPlugin.h` does) provides it in C and C++;
  nothing needs to be written. The stamp must be in the library that defines the entry function, not one it links.
  A plugin built for 2.9 is refused with a message saying it must be rebuilt, see
  [API changes]({{ '/api_changes/plugin-interface-2.10/' | relative_url }}).

## Starting from the template

`source/plugins/template` in the UDA repository holds `templatePlugin.cpp`, `templatePlugin.h` and a `CMakeLists.txt`
that registers it as `TEMPLATEPLUGIN` (a test plugin, so a default server does not run it). Its `CMakeLists.txt` is for the UDA source tree (it uses `include( plugins )` and needs LibXml2): out of tree, copy the two
sources and use the `CMakeLists.txt` of [Your first plugin]({{ '/plugins/quickstart/' | relative_url }}) instead. In the tree, copy the directory, rename
the files and entry function, and drop `TEST_PLUGIN` from the `uda_plugin()` call so the plugin is registered. It is
C++ with one static `TemplatePlugin` object, so state such as open file handles is kept between calls, and the
`reset` request (and `plugin_interface->housekeeping`) frees it. It also answers the standard functions
`help`, `version`, `builddate`, `defaultmethod` and `maxinterfaceversion`.

## Building against an installed UDA

Set `CMAKE_PREFIX_PATH` to a UDA installation that has the development headers, the client runtime and the plugin
libraries (the `Plugin` component), and use the installed `uda_plugin()` helper:

```cmake
find_package(UDA CONFIG REQUIRED COMPONENTS Plugin)
uda_plugin(NAME DEMO LIBNAME demo_plugin ENTRY_FUNC demoPlugin INTERFACE_VERSION 2 SOURCES demo.cpp)
```

The complete worked example is [Your first plugin]({{ '/plugins/quickstart/' | relative_url }}); every argument is in
[uda_plugin() and linking]({{ '/plugins/cmake-reference/' | relative_url }}). Without CMake, `pkg-config --cflags --libs uda-plugins` (with `PKG_CONFIG_PATH` set to the `pkgconfig` directory under the UDA library directory: `lib/pkgconfig` in the `LEGACY` layout, `<libdir>/pkgconfig` in others). `INTERFACE_VERSION` defaults to 1.

## The deprecated plugin API

Plugins written before interface version 2 report errors and log through library-global state (`RAISE_PLUGIN_ERROR`,
`addIdamError()`, `UDA_LOG`, ...). They keep working until 3.0 through `libuda_plugins_legacy`. The replacements are
in [Migrating a plugin to 2.10]({{ '/plugins/migrating/' | relative_url }}).

## Plugins shipped with UDA

They are in `source/plugins`: `bytes`, `help`, `uda` (forwards requests to another server) and the test plugins.
The installed SDK is exercised by `test/plugin_consumer`, which builds plugins outside the tree with
`find_package(UDA CONFIG REQUIRED COMPONENTS Plugin)`.

## Where each old section went

| Old section | Now |
|---|---|
| <span id="uda-plugin"></span>UDA plugin | [Creating a UDA plugin](#creating-a-uda-plugin) (the start of this page) |
| <span id="structure-of-a-plugin"></span>Structure of a plugin | [The entry function](#the-entry-function) |
| <span id="the-plugin-abi-stamp"></span>The plugin ABI stamp | [Interface versions and the ABI stamp](#interface-versions-and-the-abi-stamp) |
| <span id="accessing-function-name-and-arguments"></span>Accessing function name and arguments | [Arguments and returning data]({{ '/plugins/arguments-and-data/' | relative_url }}) |
| <span id="reporting-errors"></span>Reporting errors | [Errors, logging and calling other plugins]({{ '/plugins/errors-and-logging/' | relative_url }}#reporting-errors) |
| <span id="using-the-shared-helpers"></span>Using the shared helpers | [Shared helpers]({{ '/plugins/errors-and-logging/' | relative_url }}#shared-helpers) |
| <span id="linking"></span>Linking | [uda_plugin() and linking]({{ '/plugins/cmake-reference/' | relative_url }}#what-a-plugin-links) |
| <span id="calling-other-plugins"></span>Calling other plugins | [Calling other plugins]({{ '/plugins/errors-and-logging/' | relative_url }}#calling-other-plugins) |
| <span id="logging"></span>Logging | [Logging]({{ '/plugins/errors-and-logging/' | relative_url }}#logging) |
| <span id="interface-versions"></span>Interface versions | [Registering a plugin]({{ '/plugins/registration/' | relative_url }}#interface-version) |
| <span id="returning-data-from-a-plugin"></span>Returning data from a plugin | [Returning data]({{ '/plugins/arguments-and-data/' | relative_url }}#returning-data) |
| <span id="plugin-configuration-file"></span>Plugin configuration file | [Registering a plugin]({{ '/plugins/registration/' | relative_url }}) |
| <span id="copying-the-template-plugin"></span>Copying the template plugin | [Starting from the template](#starting-from-the-template) |
