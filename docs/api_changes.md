---
layout: default
title: API changes
nav_order: 7
---

# API changes

This page aims to detail specific changes to the UDA client API, as well as describing how deprecations will be managed.


## Notable release history

| UDA version | Description of API changes |
|:------------|:---------------------------|
| 2.7.0 | Some accidental breaking api changes are introduced, including some name changes from idam to uda, and the introduction of a new `client_flags` argument to some functions |
| 2.7.6 | A legacy mapping header is introduced which reintroduces the syntax that was lost in 2.7.0, while keeping the option to use new updated names (such as udaFree instead of idamFree) |
| (planned) 3.0.0 | Removal of all references to legacy "idam" name in all api functions. Imposing consistent naming convention in all API functions. Legacy API mapping header to be updated to permit continued use of old names for a more forgiving deprecation of old syntax |


## Plugin interface changes (next release)

These change how plugins are built and how they report errors and log. See [Creating a UDA plugin](creating_plugins.md)
for the current rules.

- **Deprecated plugin API (removed in 3.0).** Plugins report through their `IDAM_PLUGIN_INTERFACE`
  (`UDA_PLUGIN_RAISE_ERROR`, `UDA_PLUGIN_LOG`, ...). The older API (`RAISE_PLUGIN_ERROR*`, `FIND_REQUIRED_*`,
  `addIdamError()`, `UDA_LOG`, `makeRequestData()`, `printDataBlock()`, ...) moves to a new library,
  `libuda_plugins_legacy`, whose errors and log messages the server collects. Plugin source that uses it builds
  unchanged through pkg-config's `uda-plugins`, with a compiler warning on each use. In the following 2.x release it
  will need `uda-plugins-legacy`, and in 3.0 it is removed. See
  [The deprecated plugin API](creating_plugins.md#the-deprecated-plugin-api) for the replacements.
- **Linking.** `libuda_plugins` no longer contains the client or server, and `uda-plugins` no longer adds
  `-luda_server`. A plugin that uses the UDA client API adds `uda-client` (or `LINK_CLIENT` with `uda_plugin()`).
  A build that names the libraries itself rather than using pkg-config needs `-luda_plugins_legacy` if the plugin
  uses the deprecated API (on Windows: `uda_plugins_legacy.lib`).
- **Plugin binaries.** Plugins built against an earlier release that call the helper forms (`makeRequestData()`,
  `printDataBlock()`, ...) or the error functions must be rebuilt: on macOS and Windows those symbols were bound to
  `libuda_plugins`, which no longer has them. (As before, plugins are only supported with the server release they
  were built for.)
- **Shared helpers.** Helpers that can fail or log have new `uda...(const UDA_DIAGNOSTICS*, ...)` forms (for example
  `udaMakeRequestData()`, `udaServerSubsetData()`, `udaPrintDataBlock()`); plugins pass
  `udaPluginDiagnostics(plugin_interface)`.
- **Interface version 2** adds host logging (`log_function`, `log_context`, `log_level`). The registration
  configuration's interface-version field now matters: the server gives each plugin the lower of that version and
  its own, and refuses plugins registered for a newer one. Under a version 1 host, `UDA_PLUGIN_LOG` does nothing.
- **Downloadable files.** `check_allowed_path()` and `open_downloadable_file()` are deprecated and no longer report
  why a path was refused; `udaCheckAllowedPath()` and `udaOpenDownloadableFile()` record the reason on the plugin
  interface.
- **Argument lookup.** `findUnsignedLongValue()` treats a negative value as not supplied.
- **Subsetting.** A malformed subset (for example a non-integer index or too many `:` elements) now fails the
  request with an error instead of being misread. Index ranges are checked: a zero stride or a start outside the
  dimension fails, an end beyond the dimension is clamped, and a stride that does not divide the range keeps the
  final partial step (`[0:10:3]` gives 4 elements, previously 3).
- **BYTES plugin.** Some error messages and codes have changed; failures now carry the underlying system error.
- **Log layout.** Plugin log lines use the same layout as the server's own (time, file and line), prefixed with the
  plugin's name. Timestamps are now UTC, as their trailing `Z` always claimed (they were local time), and the
  microseconds field is zero padded.

## The legacy api headers

Where old functions names are deprecated the old syntax may still be available in a header file mapping the old syntax to the new. This will allow codes to continue to build against newer UDA library versions until they are ready to update. 

The naming convention for these header files is that they mirror the existing headers they correspond to but with the word legacy added. For example to create a name mapping for a function which is declared in the `client.h` file, such as `udaFree`, the new header will be called `legacy_client.h`. To make use of a previous API function signature that is being replaced, client code simply needs to include the corresponding legacy header. 

The full set of existing legacy api header files will be described below. 

### legacy_client.h
This header contains the mappings for all functions from `client/client.h` The format of the file is as shown below and simply provides a mapping from the new names (`udaFree`) back to the deprecated syntax (`idamFree`). By including this header in client code, the old names are made available again.

```c++
LIBRARY_API inline void idamFree(int handle)
{
    udaFree(handle);
}

LIBRARY_API inline void idamFreeAll()
{
    udaFreeAll();
}
```

### legacy_accAPI.h
This header contains the mappings for all functions from `client/accAPI.h` whose definitions were changed in release 2.7.0. Note that to implement this header some API functions had to be changed to pre-empt the new v3.0 syntax (such as `udaUnlockThread` instead of `unlockUdaThread` ). It's also worth being aware of the two options available: either to enable the interface using the extra `client_flags` argument or the one without. The version without `client_flags` is the default and the other behaviour can be enabled by setting a compile flag called `UDA_CLIENT_FLAGS_API`.

```c++
#ifdef UDA_CLIENT_FLAGS_API

 LIBRARY_API inline DATA_BLOCK* acc_getCurrentDataBlock(CLIENT_FLAGS* client_flags)
{
    return udaGetCurrentDataBlock();
}

LIBRARY_API inline void unlockUdaThread(CLIENT_FLAGS* client_flags)
{
    udaUnlockThread();
}

LIBRARY_API inline void freeIdamThread(CLIENT_FLAGS* client_flags)
{
    udaFreeThread();
}

#else

LIBRARY_API inline DATA_BLOCK* acc_getCurrentDataBlock()
{
    return udaGetCurrentDataBlock();
}

LIBRARY_API inline void unlockUdaThread()
{
    udaUnlockThread();
}

LIBRARY_API inline void freeIdamThread()
{
    udaFreeThread();
}
```
