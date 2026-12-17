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
| 2.10.0 | Server authentication (unreleased before 2.10): bearer tokens without an `exp` claim are now refused (error 704). Deployments that issue exp-less tokens must set `UDA_SERVER_OIDC_ALLOW_NO_EXP=1` (or `allow_no_exp = true` per provider) |
| 2.10.0 | Batch error policies: `idamGetBatchAPIEx` (C), `uda::Client::get_batch(..., BatchErrorPolicy)` (C++) and `Client.get_batch(..., errors=)` (Python) report which request of a batch failed and, with the opt-in collect policy, return the results of the requests that succeeded. `idamGetBatchAPI` and the policy-less `get_batch` are unchanged apart from the notes below |
| 2.10.0 | Shared library ABI: `CLIENT_BLOCK` gained `authenticationBlock`, which also moves every `DATA_BLOCK` field after `client_block`. The shared libraries that carry these structures (`libuda_client`, `libuda_cpp`, `libfatuda_*`, `libuda_plugins`, `libuda_plugins_legacy`, `libuda_server`, `libuda_serialisation`) now carry the ABI version in their name: SOVERSION **2.10**, the product version in which the ABI last changed (`libuda_client.so.2.10`, `libuda_client.2.10.dylib`, `uda_client-2.10.dll`, or `libuda_client-2.10.dll` with MinGW; the Windows import library is still `uda_client.lib` or `libuda_client.a`. Because of the dot, a program that calls `LoadLibrary` itself must pass the full file name, extension included). It is raised only when the ABI changes, and not with every release. An application, IDL module or other client built against 2.9.x will not start against 2.10 until it is rebuilt; without the new name it would run and corrupt memory (`udaSaveProperties()` returns a `CLIENT_BLOCK` by value, and `getIdamDBlock()` fills a caller's `DATA_BLOCK`). Rebuild everything that links UDA, and every out-of-tree plugin: the server reports a plugin that still names `libuda_*.so.2` as built against an older UDA |
| 2.10.0 | The C++ wrapper (`uda_cpp`) requires C++17: `client.hpp` uses `std::optional`. The UDA build and the Linux packages (deb, rpm) install the wrapper with pkg-config modules only, and `uda-cpp` and `uda-fat-cpp` name no `-std` (so that a C++20 consumer is not pulled back to C++17): pkg-config users add it themselves, `-std=c++$(pkg-config --variable=cxx_std uda-cpp)` (17). On a compiler that defaults to C++14, such as GCC 8 on Rocky Linux or RHEL 8, an unchanged 2.9.x build line fails until it is added; GCC 11 and later default to C++17. The standalone C++ wrapper build (`source/wrappers/c++`) installs a CMake package, `UDACpp`, whose targets `UDA::cpp_static` and `UDA::cpp_shared` set the standard (`cxx_std_17`), so projects that link them need no change. Headers compiled below C++17 stop with an error that names the requirement |
| 2.10.0 (protocol version 11) | Dimension compression becomes lossless, and a new client option, `noDimCompression` (`NO_DIM_COMPRESSION` in Python, `PROP_NO_DIM_COMPRESSION` in C++), switches it off. `udaResetProperties()` resets this option too. See [Dimension compression](client_usage.html#dimension-compression). No existing functions change |
| 2.10.0 | `GET_SCALAR` (`get_scalar`) reduced a rank 1 result whenever a compressed dimension started at zero, including a varying axis such as 0, 1, 2 ... (keeping all its values on a rank 0 result), and did not reduce an all-zero one. It now reduces only when every value of the dimension is zero (origin zero and step zero, or a single element at zero): results that depended on the old reduction of a zero-start axis keep their dimension. A single-element result still reduces, as in 2.9.3; a multi-element index axis starting at 0 no longer reduces; an all-zero axis now does. Only dimensions that are compressed (a plugin's model) are considered, as before |
| (planned) 3.0.0 | Removal of all references to legacy "idam" name in all api functions. Imposing consistent naming convention in all API functions. Legacy API mapping header to be updated to permit continued use of old names for a more forgiving deprecation of old syntax |


## Plugin interface changes (2.10.0)

These change how plugins are built and how they report errors and log. See [Creating a UDA plugin](creating_plugins.md)
for the current rules.

- **Plugin binaries built before 2.10 are refused.** The plugin ABI changed: `CLIENT_BLOCK`, and so `DATA_BLOCK`, which
  embeds it, gained the authentication block, moving `opaque_type`, `opaque_count`, `opaque_block`,
  `totalDataBlockSize` and `cachePermission` by 16 bytes. A plugin built for 2.9.x writes those fields at the old
  offsets and corrupts the server's heap, so the server loads only plugins that carry the ABI stamp
  (`udaPluginAbiVersion`, defined by including `plugins/pluginStructs.h`). A refused plugin is not called: the server
  logs an error (with the stamp it found, 0 for none) and a client that uses it is told the plugin was not built for this
  server's plugin ABI (it needs the 2.10 or later headers) and must be rebuilt.
  To migrate, rebuild every plugin against the 2.10 headers (with `uda_plugin()` or pkg-config's `uda-plugins`);
  no source change is needed unless the plugin copies a `DATA_BLOCK` or `CLIENT_BLOCK` by value or depends on their
  size. The stamp must be in the plugin library itself (the library that defines its entry point), not in a library it
  links; code that reads `PLUGIN_DATA.status` as a boolean must compare it with `UDA_PLUGIN_OPERATIONAL`, because a
  refused plugin has a status that is neither operational nor `UDA_PLUGIN_NOT_OPERATIONAL`. There is no stamp, and no
  check, on Windows. `UDA_PLUGIN_ABI_VERSION` is increased whenever the layout of a structure shared with plugins
  changes, and the `test_plugin_abi` unit test pins those layouts.
- **Deprecated plugin API (removed in 3.0).** Plugins report through their `IDAM_PLUGIN_INTERFACE`
  (`UDA_PLUGIN_RAISE_ERROR`, `UDA_PLUGIN_LOG`, ...). The older API (`RAISE_PLUGIN_ERROR*`, `FIND_REQUIRED_*`,
  `addIdamError()`, `UDA_LOG`, `makeRequestData()`, `printDataBlock()`, ...) moves to a new library,
  `libuda_plugins_legacy`, whose errors and log messages the server collects. Plugin source that uses it builds
  unchanged through pkg-config's `uda-plugins`. Compiler warnings on each use are opt-in: define
  `UDA_PLUGIN_DEPRECATION_WARNINGS` (they are not on by default, so `-Werror` builds are unaffected). In the following 2.x release it
  will need `uda-plugins-legacy`, and in 3.0 it is removed. See
  [The deprecated plugin API](creating_plugins.md#the-deprecated-plugin-api) for the replacements.
- **Linking.** `libuda_plugins` no longer contains the client or server, and `uda-plugins` no longer adds
  `-luda_server` (it still requires `uda-client`, as before). With `uda_plugin()`, `LINK_CLIENT` selects the client.
  A build that names the libraries itself rather than using pkg-config needs `-luda_plugins_legacy` if the plugin
  uses the deprecated API (on Windows: `uda_plugins_legacy.lib`).
- **Error records.** When the server collects a plugin's errors, a record identical (type, code, location, message) to one already queued for the client is dropped, so an error is reported once.
- **Order of legacy error records.** On Linux and other ELF platforms, error records from a plugin using the
  deprecated API keep the order they were raised in. Where the compatibility library is in effect (macOS, Windows),
  records from a plugin that a legacy plugin calls come before the caller's own pending records.
- **Name-value pairs in nested calls.** A plugin called through `udaCallPlugin()` (or `call_plugin`) with arguments,
  such as `"PLUGIN::fn(c=3)"`, sees only its own pairs, as before; it no longer overwrites the caller's pairs (an
  earlier release corrupted them and leaked the child's). A call with no arguments, such as `"PLUGIN::fn()"`, still
  inherits the caller's pairs, now as a private copy that is freed when the call returns. A called plugin that keeps a
  pair's string beyond the call, for example in the data block, must copy it.
- **Server-only functions.** An out-of-tree plugin that called a server-only function (for example
  `getServerEnvironment`, `makeServerRequestBlock` or `getPluginAddress`) now fails to link on macOS and Windows, or
  with `-z defs`; use the plugin interface instead (`environment`, `request_data`, `udaCallPlugin`).
- **Lazy plugin loading (opt-in).** With `UDA_PLUGIN_LAZY_LOAD=1` (also `true`, `yes`, `on`; unset or any false or
  unrecognised value is the default, eager loading) the server registers external plugins at start and opens each
  library at the plugin's first use. Each connection is its own server process, so a connection no longer loads
  plugins it never calls; the benefit is largest with heavy libraries. Differences to expect: a library that cannot be
  loaded is reported when the plugin is first used and not at start (run deployment checks in eager mode);
  `HELP::services()` lists registered plugins that have not been tried yet; library constructors run in the order
  plugins are first used. An out-of-tree plugin that tests or calls another plugin's `idamPlugin` itself must call
  `udaEnsurePluginLoaded()` (`server/pluginLoader.h`) first, or use `udaCallPlugin()`, which does. Eager mode is
  unchanged, and its constructor output is not captured (existing behaviour): if the server binary is started
  directly with the connection on its stdout (inetd style), output a plugin library writes to stdout or stderr while it
  is loaded at start reaches the client and breaks the connection (the shipped `udaserver.sh` sends stdout to
  `server.log`, where it is harmless). Lazy loading loads under the same output capture as the plugin call, so such a
  library works there. A nested call to a plugin that failed to load at start now reports the same "registered but could
  not be loaded" error as a data request for it, in eager mode too.
- **Plugin interface structure.** The structure passed to a plugin is always the full-size host one, whatever interface
  version was negotiated. Plugins still must not read the version 2 fields of a version 1 interface; `libuda_plugins`
  reads the log sink from any interface it is given, so that a failed load of a nested plugin reaches the server log.
  An interface a plugin builds itself and passes to `callPlugin` or `udaDispatchPlugin` must therefore be a copy of the
  one it was given, or zero-initialised.
- **Plugin binaries.** Plugins built against an earlier release that call the helper forms (`makeRequestData()`,
  `printDataBlock()`, ...) or the error functions must be rebuilt: on macOS and Windows those symbols were bound to
  `libuda_plugins`, which no longer has them. (As before, plugins are only supported with the server release they
  were built for.)
- **Shared helpers.** Helpers that can fail or log have new `uda...(const UDA_DIAGNOSTICS*, ...)` forms (for example
  `udaMakeRequestData()`, `udaServerSubsetData()`, `udaPrintDataBlock()`); plugins pass
  `udaPluginDiagnostics(plugin_interface)`.
- **Interface version 2** adds the verified-claims pointer (`auth_payload`) followed by host logging (`log_function`,
  `log_context`, `log_level`), in that fixed order; there is no version 3. The registration
  configuration's interface-version field now matters: the server gives each plugin the lower of that version and
  its own, and refuses plugins registered for a newer one. Under a version 1 host, `UDA_PLUGIN_LOG` does nothing.
- **Downloadable files.** `check_allowed_path()` is deprecated and no longer reports why a path was refused;
  `udaCheckAllowedPath()` and the new `udaOpenDownloadableFile()` record the reason on the plugin interface.
- **Argument lookup.** `findUnsignedLongValue()` treats a negative value as not supplied.
- **Subsetting.** A malformed subset (for example a non-integer index or too many `:` elements) now fails the
  request with an error instead of being misread. Index ranges are checked: a zero stride or a start outside the
  dimension fails, an end beyond the dimension is clamped, and a stride that does not divide the range keeps the
  final partial step (`[0:10:3]` gives 4 elements, previously 3).
  Bounds and strides beyond the `int` range saturate instead of wrapping (`[0:10:4294967297]` selects one element),
  and a stride at least as long as the range selects one element.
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


## Batch requests and error policies (2.10)

Nothing changes unless you ask. `idamGetBatchAPI`, `uda::Client::get_batch(signals, sources)` and
`pyuda.Client.get_batch(signals, sources)` fail as a whole when any request fails, with the same exception
type as before (a client-side failure is a `ClientException`, a server-side one a `ServerException`).

The default is the original batch in every language: the original reply layout and exceptions, with any server. What is new is opt-in and per call (there is no sticky client property):

| API | Raise (opt-in, all or nothing, says which request failed) | Collect (opt-in) |
|-----|--------------------------------|------------------|
| C | `idamGetBatchAPIEx(..., UDA_BATCH_RAISE, items, &failure)` | `UDA_BATCH_COLLECT` |
| C++ | `get_batch(..., BatchErrorPolicy::Raise)` throws `BatchServerException` / `BatchProtocolException` | `BatchErrorPolicy::Collect` returns a `BatchItem` per request (`result` or `error`) |
| Python | `get_batch(..., errors="raise")` raises `BatchServerError` / `BatchClientError` | `errors="collect"` returns `BatchItem(data, error)` per request; the request's metadata is `data.meta` |

The batch exceptions derive from the exception `get()` would have thrown for that failure, so existing
handlers still catch them, and add `index`, `signal`, `source` and `code`. A cancel (`udaCancelAPI`,
`Client.cancel()`) fails the whole call with `UDA_REQUEST_CANCELLED` / `CancelledException` under either
policy and is never reported as the error of a request. The new C++ overloads take the policy as the last
argument; the existing overloads are untouched.

Collect, and metadata (`get_meta`) for more than one request with a policy, need protocol version 11 on both
client and server. Against an older server they fail with `UDA_BATCH_UNSUPPORTED` (18006) without sending the
request and leave the connection usable; the raise policy without `get_meta` keeps working in the legacy layout, and
a call without a policy (which is the original batch) keeps working with `get_meta` too. `UDA_INVALID_BATCH_ARGUMENT`
(18007) reports a bad argument.

Differences from the legacy behaviour that remain. `idamGetBatchAPI` and the policy-less wrappers keep the
legacy wire layout and results; the only change to them is the first bullet.

* They now reject a null `handles` array or a negative count instead of leaving the result undefined.
* Only the calls that take a policy (including raise) use the extended reply layout when both peers are at protocol 11:
  with `get_meta` each request's handle carries that request's own metadata, where the legacy layout gave every
  handle the metadata of the last request, and a failed request is reported with its index. Against an older peer
  they use the legacy layout, with the metadata behaviour of old.
* The fat client has no server to ask: the policy calls (`idamGetBatchAPIEx`) return `UDA_BATCH_UNSUPPORTED` for both
  policies; use `idamGetBatchAPI`.
