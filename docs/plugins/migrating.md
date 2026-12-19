---
layout: default
title: Migrating a plugin to 2.10
parent: Creating a UDA plugin
nav_order: 7
---

# Migrating a plugin to 2.10

Two separate things change in 2.10: every plugin must be **rebuilt** (the ABI changed), and plugin source written
before interface version 2 should **move to the new error and logging API**, which is optional until 3.0.

* TOC
{:toc}

## 1. Rebuild every plugin

A plugin built for 2.9.x is refused by a 2.10 server, which logs the stamp it found (0 for none) and tells the client:

```
UDA error: [read_data]: Plugin NOSTAMP (libnostamp_plugin.dylib) was not built for this server's plugin ABI (needs 2.10+ headers): rebuild it; see server log
```

Rebuild against the 2.10 headers with `uda_plugin()` or pkg-config's `uda-plugins`. No source change is needed unless
the plugin copies a `DATA_BLOCK` or `CLIENT_BLOCK` by value or depends on their size. Background and the byte-level
change are in [API changes]({{ '/api_changes/plugin-interface-2.10/' | relative_url }}).

## 2. Keep building old source (until 3.0)

Source that uses the deprecated API builds unchanged through `uda-plugins`, which links `libuda_plugins_legacy` for it.
The plugin from `test/plugin_consumer/plugin_legacy.cpp` (`RAISE_PLUGIN_ERROR`, `addIdamError`) compiled with the
pkg-config line from [uda_plugin() and linking]({{ '/plugins/cmake-reference/' | relative_url }}), and the server collects its
errors and log messages as before. In CMake, add `LEGACY_API` to `uda_plugin()`.

| Release | pkg-config `uda-plugins` | `uda_plugin()` | Compiler warnings |
|---|---|---|---|
| 2.10 | links `libuda_plugins_legacy` | only with `LEGACY_API` | only with `-DUDA_PLUGIN_DEPRECATION_WARNINGS` |
| the next 2.x | only through a separate `uda-plugins-legacy` | only with `LEGACY_API` | on by default |
| 3.0 | removed | removed | |

## 3. Move to the new API

Compile with `-DUDA_PLUGIN_DEPRECATION_WARNINGS` and each use is flagged with its replacement, for example:

```
warning: 'addIdamError' is deprecated: plugins should record errors on their interface with UDA_PLUGIN_RAISE_ERROR or UDA_PLUGIN_ADD_ERROR (plugins/udaPlugin.h)
```

Compile with `-DUDA_NO_LEGACY_PLUGIN_API` to prove none is left: the old names are then not declared
(`use of undeclared identifier 'addIdamError'`). `uda_plugin()` builds in-tree plugins this way unless they use `LEGACY_API`.

| Deprecated | Replacement |
|---|---|
| `RAISE_PLUGIN_ERROR(msg)` | `UDA_PLUGIN_RAISE_ERROR(plugin_interface, msg)` |
| `RAISE_PLUGIN_ERROR_F(msg, fmt, ...)` | `UDA_PLUGIN_RAISE_ERROR_F(plugin_interface, fmt, ...)` |
| `RAISE_PLUGIN_ERROR_AND_EXIT(msg, plugin_interface)` | `UDA_PLUGIN_RAISE_ERROR(plugin_interface, msg)` |
| `RAISE_PLUGIN_ERROR_EX(msg, stmt)` | run `stmt;` yourself, then `UDA_PLUGIN_RAISE_ERROR(plugin_interface, msg)` (the old macro runs `stmt` before returning 999) |
| `FIND_REQUIRED_<TYPE>_VALUE(nvl, var)` | `UDA_PLUGIN_FIND_REQUIRED_VALUE(plugin_interface, nvl, var, <Type>)` |
| `FIND_REQUIRED_<TYPE>_ARRAY(nvl, var)` | `UDA_PLUGIN_FIND_REQUIRED_ARRAY(plugin_interface, nvl, var, <Type>)` |
| `addIdamError(type, location, code, msg)` | `udaPluginAddError(plugin_interface, type, location, code, msg)` |
| `concatUdaError(&plugin_interface->error_stack)` | not needed: record on the interface directly |
| `UDA_THROW_ERROR(code, msg)` | `UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, code, msg)` |
| `UDA_LOG(level, fmt, ...)` | `UDA_PLUGIN_LOG(plugin_interface, level, fmt, ...)` |
| `makeRequestData(...)`, `printDataBlock(...)`, `expand_environment_variables(...)`, ... | `udaMakeRequestData(&diag, ...)`, `udaPrintDataBlock(&diag, ...)`, `udaExpandEnvironmentVariablesBounded(&diag, path, capacity)` with `diag = udaPluginDiagnostics(plugin_interface)` |
| `check_allowed_path(path)` | `udaCheckAllowedPath(plugin_interface, path)` |

The `UDA_PLUGIN_RAISE_ERROR*` macros return from the function that uses them, as the old macros did.

Then raise the registered interface version to 2 (`INTERFACE_VERSION 2`) if the plugin wants logging or claims, and
check `interfaceVersion` as shown in [Registering a plugin]({{ '/plugins/registration/' | relative_url }}#interface-version).

## What else changes

* `concatUdaError()` moves records onto the given stack instead of copying them, so they are not reported twice.
* `udaSetLogLevel()`, `udaSetLogFile()` and the other logger set-up functions do nothing: the server owns its log.
* `check_allowed_path()` does not report why a path was refused; `udaCheckAllowedPath()` and `udaOpenDownloadableFile()` do.
* A plugin that calls a server-only function (`getServerEnvironment`, `makeServerRequestBlock`, `getPluginAddress`)
  now fails to link on macOS and Windows, or with `-z defs`: use the interface (`environment`, `request_data`, `udaCallPlugin`).
