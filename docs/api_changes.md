---
layout: default
title: API changes
nav_order: 7
has_children: true
---

# API changes

This page aims to detail specific changes to the UDA client API, as well as describing how deprecations will be managed.
The release history table below is the summary; the detail of larger changes is on the pages under this one.

## Upgrading from 2.9 checklist

Everything here is stated in the table below or on the linked pages.

1. **Rebuild everything that links UDA**, including IDL modules and applications. The shared libraries carry the ABI
   version in their name (SOVERSION 2.10) and a 2.9.x build will not start against 2.10 (the "Shared library ABI" row).
2. **Rebuild every out-of-tree plugin** against the 2.10 headers: the server refuses plugins without this release's ABI stamp
   ([Plugin interface changes]({{ '/api_changes/plugin-interface-2.10/' | relative_url }})). Source that uses the deprecated plugin API
   builds unchanged through pkg-config's `uda-plugins`; with `uda_plugin()` add `LEGACY_API`. It stops working in 3.0
   ([Migrating a plugin to 2.10]({{ '/plugins/migrating/' | relative_url }})).
3. **Plugin registry (`udaPlugins.conf`)**: a file kept from 2.9.3 registers `BYTES`, `HELP` and `UDA` (and any plugin)
   at interface version 1, so they get no claims and their `UDA_PLUGIN_LOG` calls do nothing. Set field 6 to 2 for
   those built for version 2, and merge the `udaPlugins.conf.rpmnew` / `udaPlugins.conf.dpkg-dist` the package installs
   beside an edited file (`CHANGELOG.md`, "Plugin registry"; the
   field is described in [Registering a plugin]({{ '/plugins/registration/' | relative_url }})).
4. **C++ wrapper users**: compile as C++17 (the "C++ wrapper" row). pkg-config users add `-std=c++17` themselves.
5. **Servers that use bearer-token authentication**: tokens without an `exp` claim are refused. Deployments that issue them
   must set `UDA_SERVER_OIDC_ALLOW_NO_EXP=1` (or `allow_no_exp = true` per provider) (the "Server authentication" row).
6. **Check results that depended on old behaviour**: `GET_SCALAR` now reduces only an all-zero dimension, and a malformed
   subset now fails the request (the `GET_SCALAR` row; [Subsetting]({{ '/api_changes/plugin-interface-2.10/' | relative_url }})).
7. **Dimension compression is lossless** and can be switched off with `noDimCompression`; protocol version 11 (the
   "protocol version 11" row, [wire layout]({{ '/protocol/protocol-11/' | relative_url }})).
8. **Batch requests are unchanged** unless you opt in to an error policy
   ([Batch requests and error policies]({{ '/api_changes/batch-error-policies/' | relative_url }})).

## Notable release history

| UDA version | Description of API changes |
|:------------|:---------------------------|
| 2.7.0 | Some accidental breaking api changes are introduced, including some name changes from idam to uda, and the introduction of a new `client_flags` argument to some functions |
| 2.7.6 | A legacy mapping header is introduced which reintroduces the syntax that was lost in 2.7.0, while keeping the option to use new updated names (such as udaFree instead of idamFree) |
| 2.10.0 | Server authentication (unreleased before 2.10): bearer tokens without an `exp` claim are now refused (error 704). Deployments that issue exp-less tokens must set `UDA_SERVER_OIDC_ALLOW_NO_EXP=1` (or `allow_no_exp = true` per provider) |
| 2.10.0 | Batch error policies: `idamGetBatchAPIEx` (C), `uda::Client::get_batch(..., BatchErrorPolicy)` (C++) and `Client.get_batch(..., errors=)` (Python) report which request of a batch failed and, with the opt-in collect policy, return the results of the requests that succeeded. `idamGetBatchAPI` and the policy-less `get_batch` are unchanged apart from the notes on the [Batch requests and error policies]({{ '/api_changes/batch-error-policies/' | relative_url }}) page |
| 2.10.0 | Shared library ABI: `CLIENT_BLOCK` gained `authenticationBlock`, which also moves every `DATA_BLOCK` field after `client_block`. The shared libraries that carry these structures (`libuda_client`, `libuda_cpp`, `libfatuda_*`, `libuda_plugins`, `libuda_plugins_legacy`, `libuda_server`, `libuda_serialisation`) now carry the ABI version in their name: SOVERSION **2.10**, the product version in which the ABI last changed (`libuda_client.so.2.10`, `libuda_client.2.10.dylib`, `uda_client-2.10.dll`, or `libuda_client-2.10.dll` with MinGW; the Windows import library is still `uda_client.lib` or `libuda_client.a`. Because of the dot, a program that calls `LoadLibrary` itself must pass the full file name, extension included). It is raised only when the ABI changes, and not with every release. An application, IDL module or other client built against 2.9.x will not start against 2.10 until it is rebuilt; without the new name it would run and corrupt memory (`udaSaveProperties()` returns a `CLIENT_BLOCK` by value, and `getIdamDBlock()` fills a caller's `DATA_BLOCK`). Rebuild everything that links UDA, and every out-of-tree plugin: the server reports a plugin that still names `libuda_*.so.2` as built against an older UDA |
| 2.10.0 | The C++ wrapper (`uda_cpp`) requires C++17: `client.hpp` uses `std::optional`. The UDA build and the Linux packages (deb, rpm) install the wrapper with pkg-config modules only, and `uda-cpp` and `uda-fat-cpp` name no `-std` (so that a C++20 consumer is not pulled back to C++17): pkg-config users add it themselves, `-std=c++$(pkg-config --variable=cxx_std uda-cpp)` (17). On a compiler that defaults to C++14, such as GCC 8 on Rocky Linux or RHEL 8, an unchanged 2.9.x build line fails until it is added; GCC 11 and later default to C++17. The standalone C++ wrapper build (`source/wrappers/c++`) installs a CMake package, `UDACpp`, whose targets `UDA::cpp_static` and `UDA::cpp_shared` set the standard (`cxx_std_17`), so projects that link them need no change. Headers compiled below C++17 stop with an error that names the requirement |
| 2.10.0 (protocol version 11) | Dimension compression becomes lossless, and a new client option, `noDimCompression` (`NO_DIM_COMPRESSION` in Python, `PROP_NO_DIM_COMPRESSION` in C++), switches it off. `udaResetProperties()` resets this option too. See [Dimension compression]({{ '/client_usage/' | relative_url }}#dimension-compression). No existing functions change |
| 2.10.0 | `GET_SCALAR` (`get_scalar`) reduced a rank 1 result whenever a compressed dimension started at zero, including a varying axis such as 0, 1, 2 ... (keeping all its values on a rank 0 result), and did not reduce an all-zero one. It now reduces only when every value of the dimension is zero (origin zero and step zero, or a single element at zero): results that depended on the old reduction of a zero-start axis keep their dimension. A single-element result still reduces, as in 2.9.3; a multi-element index axis starting at 0 no longer reduces; an all-zero axis now does. Only dimensions that are compressed (a plugin's model) are considered, as before |
| (planned) 3.0.0 | Removal of all references to legacy "idam" name in all api functions. Imposing consistent naming convention in all API functions. Legacy API mapping header to be updated to permit continued use of old names for a more forgiving deprecation of old syntax |

## Plugin interface changes (2.10.0)

Plugins must be rebuilt for 2.10, report errors and log through their plugin interface, and may use interface
version 2. The full list of changes is on [Plugin interface changes in 2.10]({{ '/api_changes/plugin-interface-2.10/' | relative_url }});
how to write a plugin is in [Creating a UDA plugin]({{ '/creating_plugins/' | relative_url }}). The replacements for the deprecated plugin API are in
[Migrating a plugin to 2.10]({{ '/plugins/migrating/' | relative_url }}).

## The legacy api headers

Where old functions names are deprecated the old syntax may still be available in a header file mapping the old syntax to the new
(`legacy_client.h`, `legacy_accAPI.h`). See [The legacy API headers]({{ '/api_changes/legacy-headers/' | relative_url }}).

## Batch requests and error policies (2.10)

Nothing changes unless you ask: `idamGetBatchAPI` and the policy-less `get_batch` calls fail as a whole when any
request fails, as before. The opt-in raise and collect policies, and the protocol 11 requirement for collect, are on
[Batch requests and error policies]({{ '/api_changes/batch-error-policies/' | relative_url }}).

## Where each old section went

The section headings above are unchanged; these two sub-headings moved with the legacy headers page.

| Old section | Now |
|---|---|
| <span id="legacy_clienth"></span>legacy_client.h | [The legacy API headers]({{ '/api_changes/legacy-headers/' | relative_url }}#legacy_clienth) |
| <span id="legacy_accapih"></span>legacy_accAPI.h | [The legacy API headers]({{ '/api_changes/legacy-headers/' | relative_url }}#legacy_accapih) |
