# Code map and build variants

## Entry points and build variants

| Runtime form | Targets | Implementation and scope |
| --- | --- | --- |
| Thin client | `client-static`, `client-shared` | `source/client`. The native GET and PUT entry points feed `idamClient` in `udaClient.cpp`. The detailed client flow traces this implementation. |
| Socket-activated server | `server-exe` → `uda_server` | `source/server/serverMain.cpp` calls `udaServer` in `udaServer.cpp`. The shipped launcher, server startup, and Landlock views trace this target. |
| Embedded client | `fatclient-static`, `fatclient-shared` | The `FATCLIENT` branch of `source/client/udaClient.cpp` calls `fatServer` in `source/server/fatServer.cpp`. |

`CLIENT_ONLY` excludes server, plugin, and fat-client builds.
`BUILD_SHARED_LIBS` controls shared target availability and is required when building
the server and plugins. The wrapper build registers C++, Python, IDL, and Java/JNI
subject to build switches and dependency availability; the Java wrapper is off by default
(`NO_JAVA_WRAPPER=ON`). The MATLAB toolbox
(`source/wrappers/matlab`) wraps pyuda through MATLAB's Python interface and is packaged
separately. The CLI has its own `NO_CLI` switch, and `NO_WRAPPERS` or `NO_CXX_WRAPPER`
imply `NO_CLI`. The IDL wrapper has a `FAT_IDL` build option. Other wrapper directories can
exist without being part of the top-level wrapper build.

| Optional capability | Build and deployment conditions |
| --- | --- |
| TLS | Build with `ENABLE_TLS` (or `ENABLE_OIDC_AUTH`, which includes it; `SSLAUTHENTICATION` is the legacy name for `ENABLE_OIDC_AUTH`). Select the mode `off`, `server`, or `mutual` on each side. Certificate variables use `UDA_*_TLS_*` names with the earlier `UDA_*_SSL_*` names as fallbacks; an `SSL://` host still means mutual TLS. See `authentication.md`. |
| OIDC bearer tokens | Build with `ENABLE_OIDC_AUTH`, which also enables TLS and needs libcurl, jwt-cpp, and toml++. The server enables it with `UDA_SERVER_AUTHENTICATION=OIDC` and the issuer, audience, and claim-policy settings. The client sends `UDA_AUTH_TOKEN` at protocol 11. `SECURITYENABLED` cannot be combined with it. |
| Session cancellation | Built into the thin client (POSIX and Windows) and `uda_server` (POSIX); the fat client reports it as unsupported. `udaCancelAPI()` and Ctrl-C handling are off by default in C and C++, and pyuda's Ctrl-C mode is opt-in. Needs a per-connection server (xinetd, systemd `Accept=yes`, launchd) and a direct TCP path: proxies and tunnels do not forward urgent data, so the server then stops only when the plugin call finishes. |
| Linux filesystem policy | Build with `ENABLE_LANDLOCK` on Linux, run `uda_server` with a supported kernel, and provide runtime policy settings. Enforcement is enabled by default in a Landlock build and the server rejects a requested policy it cannot apply. |
| Cap’n Proto | Build with `ENABLE_CAPNP` for serialization support. XDR still carries the conversation. Below protocol version 9 the server sends a Cap'n Proto result as unsigned bytes (`legacyCapnpFallback` in `udaServer.cpp`). |
| Memcached | Configure `NO_MEMCACHE=OFF` with the dependency available, and configure the cache service used by the process. The client cache flags and the request path determine which lookup or write is attempted. |
| Client file cache | The thin client conditionally writes files with `CLIENTFLAG_FILECACHE`. Its lookup is inside the Memcached-enabled build guard and may mark entries `REQUEST_CACHED`. The modeled remote path shows a network result, since the thin client still exchanges records and consumes the returned list. |
| Plugin selection | The default build includes `bytes`, `help`, `template`, `testplugin`, and `uda`. `BUILD_PLUGINS` can select a different set. Runtime availability also depends on the selected catalogue and successful library and symbol resolution. A plugin whose library failed to load is reported as an error when requested. |
| Out-of-tree plugins | The installed package provides `UDA::plugins` and `uda_plugin()` through `find_package(UDA COMPONENTS Plugin)`, and pkg-config provides `uda-plugins`. Plugin source that uses the deprecated API builds through `libuda_plugins_legacy`; binaries built for earlier releases must be rebuilt (see `api_changes.md`). |
| Lazy plugin loading (pending) | `feature/lazy-plugin-loading-2.10`. Off by default; `UDA_PLUGIN_LAZY_LOAD=1` opens each library at its plugin's first use instead of at startup. A load failure is then reported at first use. |
| Plugin ABI stamp (pending) | `feature/plugin-abi-stamp-2.10`. The server loads only plugin libraries that carry this release's `udaPluginAbiVersion`, which including `plugins/pluginStructs.h` provides. Others are refused with a rebuild message. There is no stamp or check on Windows. |

## Components and source

| Responsibility | Principal source |
| --- | --- |
| Bindings and CLI | `source/wrappers/CMakeLists.txt`, `source/wrappers/python/pyuda/_client.py`, `source/wrappers/matlab`, `source/bin/uda_cli.cpp` |
| Request and result APIs | `source/client/udaGetAPI.cpp`, `source/client/udaPutAPI.cpp`, `source/client/accAPI.cpp` |
| Request construction and routing | `source/client/makeClientRequestBlock.cpp`, `source/clientserver/makeRequestBlock.cpp`, `source/server/serverPlugin.cpp` |
| Connection, TLS, and protocol | `source/client/connection.cpp`, `source/authentication`, `source/clientserver/protocol2.cpp`, `docs/protocol/protocol-11.md` |
| Token validation and audit | `source/server/handshake_auth.cpp`, `source/authentication/jwt_validation.cpp`, `source/authentication/jwks_cache.cpp`, `source/authentication/claim_policy.cpp`, `source/authentication/refusal_log.cpp` |
| Session cancellation | `source/client/interruptCancel.cpp`, `source/clientserver/sessionCancel.h`, `enable_session_abort` and `SessionAbortDeferral` in `source/server/udaServer.cpp` |
| Socket waits and writes | `source/server/writer.cpp`, `source/authentication/sigpipeGuard.h`, `source/client/connection.cpp` |
| Data and structured payloads | `source/clientserver/udaStructs.h`, `source/structures/genStructs.h`, `source/serialisation/schema.capnp` |
| Retrieval, derived signals, and subsetting | `source/server/serverGetData.cpp`, `source/server/applyXML.cpp`, `source/server/serverSubsetData.cpp`, `source/server/serverProcessing.cpp` |
| Plugin registry, loader, and ABI | `source/server/initPluginList.cpp`, `source/server/getPluginAddress.cpp`, `source/plugins/pluginStructs.h`, `source/plugins/udaPlugin.cpp`, `source/plugins/legacy`, `source/clientserver/udaDiagnostics.h`, `cmake/plugins.cmake` |
| Forwarded requests | `source/plugins/uda/uda_plugin.cpp` |
| Cache and observability | `source/cache`, `source/logging`, `source/server/serverStartup.cpp` |
| Startup, policy, and registration | `source/etc/uda.socket.in`, `source/etc/uda@.service.in`, `source/etc/udaserver.sh.in`, `source/etc/udaserver.cfg.in`, `source/etc/udaPlugins.conf.in`, `source/server/landlock.cpp` |

![](embed:ThinClientComponents)

![](embed:ServerComponents)

![](embed:FatClientComponents)

![](embed:PluginComponents)

![](embed:ConfigurationComponents)
