---
layout: default
title: Registering a plugin
parent: Creating a UDA plugin
nav_order: 5
---

# Registering a plugin on the server

A plugin is available to clients only if the server's plugin configuration file lists it. One line per plugin
name; `uda_plugin()` writes the line for you (`udaPlugins_<NAME>.conf`):

```
DEMO, function, demoPlugin, libdemo_plugin.dylib, *, 2, 1, 1, Demo out-of-tree UDA plugin, DEMO::add(a=1,b=2)
```


## The fields

Comma separated, `#` starts a comment, empty lines are ignored, at most 1023 characters per line.
The description must not contain a comma; the example (last field) may.

| # | Field | Meaning |
|---|---|---|
| 1 | `NAME` | the name clients use: `NAME::function(...)`, matched without regard to case |
| 2 | `TYPE` | `function` for the plugins in this guide. Others: `file` (a reader chosen by file extension), `server`, `device` (redirect to another UDA server) |
| 3 | `ENTRY_FUNC` | the C entry function in the library |
| 4 | `LIBRARY` | the shared library file name, including extension (`.so`, `.dylib`, `.dll`) |
| 5 | `*` | a placeholder for `function` plugins (a file extension for `file` plugins) |
| 6 | `INTERFACE_VERSION` | the highest [plugin interface version](#interface-version) the binary supports; empty means 1 |
| 7 | cache permission | `Y`, `y`, `T`, `t` or `1` (first character): the client may cache the result. Anything else: not cacheable |
| 8 | public use | the same characters: available to external users. Otherwise the plugin is private |
| 9 | `DESC` | a description, shown by `HELP::services()` |
| 10 | `EXAMPLE` | an example call |

A private plugin is refused when the server runs in external-user mode (the `UDA_EXTERNAL_USER` environment variable
is set). `uda_plugin()` always writes `1, 1` for fields 7 and 8.

## Where the server looks

| What | How |
|---|---|
| The configuration file | `UDA_PLUGIN_CONFIG` (set to `<etc>/plugins/udaPlugins.conf` by the shipped `udaserver.cfg`). If unset: `$UDA_SERVERROOT/udaPlugins.conf`, or `./udaPlugins.conf` |
| The library | `UDA_PLUGIN_DIR/<library>` if `UDA_PLUGIN_DIR` is set, otherwise the library name as given, found through the dynamic loader's search path (the shipped `udaserver.cfg` adds the plugin directory to `LD_LIBRARY_PATH`) |
| Plugin settings | the launcher `udaserver.sh` sources every `etc/plugins.d/*.cfg`: put the environment variables your plugin reads there |
| Test plugins | `TESTPLUGIN`, `TEMPLATEPLUGIN` and `LEGACYTEST` are installed but registered only in `udaPlugins.test.conf`. Point `UDA_PLUGIN_CONFIG` at it to run them |

If `udaPlugins.conf` cannot be opened the server fails requests with `No Server Plugin Configuration File found!`.

## Adding a plugin to an installation

Append the plugin's own file to the registry and restart nothing: each connection starts a new server process
that reads the file.

```sh
cat $UDA_PREFIX/etc/plugins/udaPlugins_DEMO.conf >> $UDA_PREFIX/etc/plugins/udaPlugins.conf
```

### install_plugin
{: #install_plugin }

`bin/install_plugin` (`install NAME`, `uninstall NAME` or `list`) edits `udaPlugins.conf` for you:

- `install NAME` appends the line or lines of the plugin's own `udaPlugins_NAME.conf` (installed with the plugin) unchanged,
  and leaves every other line of `udaPlugins.conf` as it was: fields, comments and order. A plugin that is already
  registered is refused with an error and the file is left alone.
- `uninstall NAME` removes only that plugin's line or lines.
- `list` prints the registered names and libraries.

`--config-dir` selects the plugin configuration directory. Otherwise a package (the `SYSTEM` layout, which ignores `--uda-home` and `UDA_DIR`) uses `/etc/uda/plugins`, and a source build uses `etc/plugins` under `--uda-home`, `UDA_DIR`, or its install prefix.

{: .note }
In 2.9.3 and earlier the script rewrote fields 6 to 8 of every line to `1, 1, 1` and removed the comments. If a registry
was ever edited with that script, check the interface version (field 6, which should be 2 for `BYTES`, `HELP` and `UDA`),
cache permission (field 7) and public use (field 8) of each line.

## Interface version

`interfaceVersion` on the interface is the version the server offers the plugin: the lower of field 6 and
`UDA_PLUGIN_INTERFACE_VERSION` (2). Version 2 adds, in this order, `auth_payload` (verified claims) and the host
logging fields (`log_function`, `log_context`, `log_level`); read them only when `interfaceVersion >= 2`. There is no
version 3. A server refuses to call a plugin registered for a newer version than it supports:

```
UDA error: [udaInvokePlugin]: Plugin NEWER is registered for interface version 3 but this server supports up to version 2
```

When building with `uda_plugin()`, `INTERFACE_VERSION n` writes field 6 and defines
`UDA_PLUGIN_REGISTERED_INTERFACE_VERSION` for the plugin's code, so the two agree. A plugin built another way must
keep its configuration line in step with what its code checks:

```cpp
if (plugin_interface->interfaceVersion > UDA_PLUGIN_REGISTERED_INTERFACE_VERSION) {
    UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Plugin interface version unknown to this plugin");
}
```

## Lazy loading

By default the server opens every registered library when it starts. With `UDA_PLUGIN_LAZY_LOAD=1` in
`udaserver.cfg` (also `true`, `yes`, `on`) it registers them and opens each at the plugin's first use, so a
connection does not load plugins it never calls. A library that cannot be loaded is then reported on first use, not at
start: run deployment checks in eager mode. `HELP::services()` lists plugins that have not been tried yet.
