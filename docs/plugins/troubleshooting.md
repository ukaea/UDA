---
layout: default
title: Troubleshooting plugins
parent: Creating a UDA plugin
nav_order: 8
---

# Troubleshooting plugins

Start with the server logs in the directory `UDA_LOG` names in `udaserver.cfg`. In the test installation behind these
pages are `Error.log` (errors, with the plugin's own log lines), `Access.log` (one line per request, with the
returned error code and message), `DebugServer.log` (at `UDA_LOG_LEVEL=DEBUG`) and `server.log` (startup output).
Every message below was produced by a real 2.10 server. `Error.log` also gets
`[handleRequest] [Protocol 10 Error (Receiving Client Block)]` when a client closes the connection without sending the
closedown record (`uda_cli` does; `udaFreeAll()` sends it): the server was waiting for the next request. It is expected at
connection close and is not a plugin error (a client that called `udaFreeAll()`
leaves no such entry).

| What the client sees | Cause and fix |
|---|---|
| `[read_data]: Error locating data plugin` | The name is not in the plugin configuration: no line for it in `udaPlugins.conf`, or `UDA_PLUGIN_CONFIG` points at another file. See [Registering a plugin]({{ '/plugins/registration/' | relative_url }}) |
| `[initPluginList]: No Server Plugin Configuration File found!` | `UDA_PLUGIN_CONFIG` (or the default `udaPlugins.conf`) cannot be opened |
| `Plugin NAME is registered but could not be loaded (library 'libx.dylib', symbol 'sym'); see server log` | The library is not on the search path (the log says `Cannot open the target shared library`), or it has no such entry function (`Cannot locate symbol sym`). Check field 4 and field 3 of the line, `UDA_PLUGIN_DIR` and the library path |
| `Plugin NAME (libx.dylib) was not built for this server's plugin ABI (needs 2.10+ headers): rebuild it` | The library has no plugin ABI stamp of this release. Rebuild it against the 2.10 headers with `uda_plugin()` or `uda-plugins`; the stamp must be in the library that holds the entry function. The log has `Refusing plugin library ...: stamp 0 (0 = none); this server needs ABI 2` |
| `Plugin NAME is registered for interface version 3 but this server supports up to version 2` | Field 6 of the line is higher than 2. Correct it |
| `[demoPlugin]: Unknown function requested` (the example's own message) | The function name in the request is not handled. Case does not matter in the request |
| the client's error code is 999 and the message generic | The plugin returned non-zero without recording an error. Use `UDA_PLUGIN_RAISE_ERROR_CODE` |

| What you see on the server or at build time | Cause and fix |
|---|---|
| `Unknown function 'reset'` in `Error.log` on every connection | The server calls each loaded plugin with `reset` at cleanup. Return 0 for it, as the [first plugin]({{ '/plugins/quickstart/' | relative_url }}) does |
| `uda_plugin requires NAME, LIBNAME, ENTRY_FUNC and SOURCES.` although all are given | The `NAME` value is itself a keyword of `uda_plugin()` (`EXAMPLE`, `TYPE`, `VERSION`, `SOURCES`, ...). Rename the plugin |
| the library loads but `UDA_PLUGIN_LOG` writes nothing | The server logs one warning per plugin per process: `plugin NAME is being called with interface version 1, but it (or the library on its behalf) uses ..., which needs version 2 and has no effect under version 1. If the plugin was built for version 2, set the interface version (sixth field) of its entry in udaPlugins.conf to 2; ...`. The plugin is registered for interface version 1 (field 6), or the line is below `UDA_LOG_LEVEL`. A registry kept from 2.9.3 can have version 1 on every line, and a registry that was edited with the 2.9.3 `install_plugin` script had its fields rewritten (see [Registering a plugin]({{ '/plugins/registration/' | relative_url }}#install_plugin)) |
| `needs a UDA library of an older ABI (libuda_*.so.2 or .2.dylib)` in the log | The plugin was linked against UDA 2.9 libraries. Rebuild it against this one |
| errors recorded in the plugin do not reach the client | The plugin records them through the client library or global state. Record on `plugin_interface` ([Errors]({{ '/plugins/errors-and-logging/' | relative_url }})) |
| the connection breaks when a plugin library is loaded | Something wrote to stdout or stderr while the library loaded or ran: under xinetd that is the client connection. Log through `UDA_PLUGIN_LOG` |
| `use of undeclared identifier 'addIdamError'` | The plugin is built with `UDA_NO_LEGACY_PLUGIN_API` (as `uda_plugin()` does without `LEGACY_API`). [Migrate]({{ '/plugins/migrating/' | relative_url }}) or add `LEGACY_API` |
| a plugin fails to link on macOS or Windows (or with `-z defs`) | It calls a server-only function such as `getServerEnvironment()`. Use the plugin interface instead |

To see what the server thinks is registered, call `HELP::services()` (for example
`uda_cli -p PORT --request "HELP::services()" --source ""`): it lists every plugin with its description and example.
