# Changelog

This file lists what to check when upgrading. The client API and ABI changes are listed in
[docs/api_changes.md](docs/api_changes.md), and each release's full notes are its GitHub release text.

<!-- set version/date at tag -->
## 2.10.0 (unreleased)

### Upgrading to 2.10

These changes take effect as soon as a site upgrades from 2.9.x. For API and ABI details, see
[docs/api_changes.md](docs/api_changes.md).

**Rebuild everything that links UDA.**
- The libraries now carry ABI version 2.10 (`libuda_client.so.2.10`, `libuda_client.2.10.dylib`,
  `uda_client-2.10.dll`). Rebuild native programs, wrappers and plugins against 2.10.
- On Linux and macOS the server refuses a plugin built for 2.9.x. Windows does not check, so rebuilding
  is the only protection there.
- Old plugin source builds with `uda_plugin()` only with `LEGACY_API`, plus `LINK_CLIENT` if it uses the
  client API. pkg-config `uda-plugins` builds it unchanged.
- A plugin that names its own libraries must link `-luda_plugins_legacy` before `-luda_client`. With
  `-luda_plugins -luda_client`, the deprecated error and log functions bind to the client library's
  copies, and on macOS the client then sees "no error details" and nothing is logged.

**Plugin registry (`udaPlugins.conf`).**
- The sixth field of an entry (index 5, counting from 0) is the plugin's interface version, and the
  server now enforces it. A plugin registered as 1 gets no claims, and its `UDA_PLUGIN_LOG` calls do
  nothing.
- `BYTES`, `HELP` and `UDA` are version 2 in 2.10. A `udaPlugins.conf` kept from 2.9.3 registers them as
  1, so they lose their logging and claims: take their entries from the 2.10 configuration.
- The packages install the test plugins (`TESTPLUGIN`, `LEGACYTEST`, `TEMPLATEPLUGIN`) but register them
  only in `udaPlugins.test.conf`. To opt in for basic functionality tests, run
  `install_plugin install TESTPLUGIN`, or point `UDA_PLUGIN_CONFIG` at `udaPlugins.test.conf`.
- An edited `udaPlugins.conf` is kept through an upgrade, with its old registrations. The new one is
  installed beside it as `udaPlugins.conf.rpmnew` (RPM) or `udaPlugins.conf.dpkg-dist` (DEB): merge it. On a
  site with its own plugins, add the test plugins with `install_plugin install TESTPLUGIN` rather than
  pointing `UDA_PLUGIN_CONFIG` at `udaPlugins.test.conf`, which lists only the bundled plugins.
- A request to a registered plugin whose library could not be loaded fails with 999 ("Plugin NAME is
  registered but could not be loaded …; see server log"; for a library built against another UDA version,
  a message telling you to rebuild it), where 2.9.3 returned empty data and no error.
- `UDA_PLUGIN_FAIL_ON_LOAD` is read as a boolean: 0/false/no/off turn it off, and unset or empty leaves
  it off. 2.9.3 turned it on for any value, including `0`.

**Session abort.**
- When a 2.10 client cancels a request, its server process exits at once with status 151. Custom
  systemd units need `SuccessExitStatus=0 151`; the installed `uda@.service` has it.
- `UDA_SERVER_SESSION_ABORT=0` turns it off. A value that is not a boolean also turns it off, with a
  warning. An empty value counts as unset, so abort stays on.

**TLS and authentication.**
- Clients verify the server's hostname on mutual-TLS connections too. A client that connects by an alias
  or an IP address not in the server certificate fails after the upgrade. Only
  `UDA_CLIENT_TLS_VERIFY_HOSTNAME=0` (or `false`, `no`, `off`) turns the check off.
- `-DSSLAUTHENTICATION=ON` now means TLS plus OIDC (libcurl, jwt-cpp and toml++). For TLS only, build
  with `-DENABLE_TLS=ON`.
- A misspelt `UDA_SERVER_TLS_MODE` or `UDA_CLIENT_TLS_MODE`, or `UDA_SERVER_AUTHENTICATION` on a server
  built without OIDC, refuses every connection.
- With `UDA_SERVER_AUTHENTICATION` set, the server cache is not used.
- The client sends its token once per connection, in the handshake. The server never keeps a token or
  passes it to plugins.
- A refused client is told a fixed sentence ending `[reason=<REASON_CODE>]`. The detail is only in the
  server's `refused_requests.log`.
- While `UDA_AUTH_TOKEN` is set, the client does not use its file or memcached caches. An empty
  `UDA_AUTH_TOKEN` counts as unset: no token is sent and the caches stay in use. client2 (experimental, off
  by default) does not apply this.
- After a 706 (token expired) the client closes the connection, and the next request reconnects with the
  token `UDA_AUTH_TOKEN` then holds.
- An identity provider on a private CA: instead of installing the CA system-wide, you can name it with
  `UDA_SERVER_OIDC_CA_BUNDLE` (or `ca_bundle` per provider, which wins). It replaces the system trust store
  for that provider's fetches. A missing or unreadable file does not stop the server starting: every bearer
  token is refused with 701, and the path appears only in the server log. Check that a token is accepted
  after setting it. Use an absolute path that untrusted users cannot write to.

**Landlock (source builds with `ENABLE_LANDLOCK=ON` only).**
- Experimental in 2.10. It fails closed: on a kernel without Landlock enabled or with Landlock ABI below 3
  every connection is dropped, and a `udaserver.cfg` kept from 2.9.3 grants no paths. Start from the 2.10
  `udaserver.cfg`.
- An unrecognised `UDA_LANDLOCK` value drops every connection. In builds without Landlock (the packages),
  a non-empty `UDA_LANDLOCK_*_PATHS` list, or `UDA_LANDLOCK` on, requests a policy, which such a build
  refuses, dropping every connection; `UDA_LANDLOCK=off` overrides the path lists. An empty variable
  counts as unset.
- With an OIDC CA bundle set, list that file in `UDA_LANDLOCK_READONLY_PATHS`. A missing entry is not
  caught when the configuration is loaded; the identity-provider fetches fail instead (702 or 703).

**Data values and shapes.**
- Dimension values from plugin-supplied models (methods 0, 1 and 3) are decoded with corrected
  arithmetic, so a float axis can change in its last bits.
- A regular axis from a 2.9.x server is rebuilt by a 2.10 client as start + i × step; a 2.9.x client
  adds the step repeatedly. On long `float` axes the two can disagree by many steps (measured: up to about
  100 steps at 100,000 points, about 9,500 at 1,000,000; about 1e-5 of a step on `double` axes). The 2.10
  values were closer to the original data in every measured case.
- A malformed dimension model fails the request with error 44 or 45 instead of returning bad data.
- With a memcached cache (server or client; source builds with `-DNO_MEMCACHE=OFF` only): flush memcached
  when upgrading, or wait until existing entries expire (`UDA_CACHE_EXPIRY`, default 24 h). Older entries
  can hold compressed dimension models, which a 2.10 client rebuilds as above. 2.10 stores dimensions
  expanded, so entries are larger: consider raising `memcached -I` (1 MB by default). An entry that does
  not fit is skipped with a warning in the log, and the result is returned uncached. Only the first
  failed cache write in a process is logged at WARN, and the server runs one process per connection.
- If you upgrade the server first, 2.9.x clients see the data changes too: compressed axes reach them
  exactly or uncompressed (some transfers are larger), and the server-side subsetting, `get_scalar` and
  44/45 changes apply to them.
- `get_scalar` reduces a rank-1 result only when its axis is all zero. An axis that varies (0, 1, 2, …)
  is kept.
- Subsets: `[0:10:3]` returns four values with a four-point dimension (2.9.3 gave a three-point
  dimension); rank-2 subsets along dimension 0 return correct values; value subsets are applied (every
  one failed with "No Data" in 2.9.3), compared in double precision, with `!=` dropping exact matches and
  `!~=` the nearest value; a zero stride or an out-of-range start is an error; an out-of-range end is
  clamped; a malformed subset fails the request. Value subsets in signal-database XML now apply where they
  used to fail.
- `UDA_DOWNLOADABLE_PATHS` matches whole path components: `/data` no longer allows `/data2`.

**pyuda.**
- After a parent process has used the connection, any call in a forked child raises
  `pyuda.ClientException`. Make the first request in the workers, or use the `spawn` or `forkserver`
  start methods.
- `get_property('altrank')` returns an `int`, and `altdata` is a boolean flag.
- `Client.test_connection()` makes its request from a separate Python interpreter;
  `test_tcp_connection()` is a TCP-only check.

**Logs.**
- Timestamps are UTC with six-digit microseconds. Server log files are opened in append mode
  (`UDA_LOG_MODE=w` restores truncation). `refused_requests.log` is always created. Check log parsers and
  rotation.

**Building.**
- The C++ wrapper headers need C++17. The `uda-cpp` and `uda-fat-cpp` pkg-config modules add no `-std`
  flag, so on a compiler that defaults to C++14 (GCC 8 on Rocky or RHEL 8) add
  `-std=c++$(pkg-config --variable=cxx_std uda-cpp)`. The standalone C++ wrapper's CMake package sets it.
- pkg-config: the plain modules no longer add libxml2's flags, `Requires: fmt`, `-luda_serialisation` or
  the memcached libraries, as 2.9.3's did; `Requires` is `libtirpc` only, where needed. The libraries needed
  only for static linking (OpenSSL, fmt, libxml2, memcached) are in `Libs.private`: static consumers must
  add `--static`. If you took the libxml2 include path or fmt from `uda-client`, use their own modules.
  Cap'n Proto builds have a `uda-serialisation` module for the serialisation API, and no longer give every
  `uda-client` consumer Cap'n Proto's flags (2.9.3's `Requires: capnp`): if your code uses Cap'n Proto
  headers itself, ask for `capnp` directly. In memcached builds, the libmemcached libraries are now
  `--static` only. When shared libraries
  are built, `-shared` variants (`uda-client-shared` and so on) list only the shared libraries.
- Installed headers: `server/pluginInterface.h` (host functions, `extern "C"`) is new; `udaGetData()` takes
  an opaque `const AUTH_PAYLOAD*`, so no installed header needs nlohmann/json.
- The Java wrapper and `uda_server2` are no longer built by default.
- CMake 3.14 or newer is required; the unit tests need 3.16 and the `.deb` needs 3.20.
  `-DUDA_BUILD_TESTS=OFF` (default `ON`) skips the tests, so a server build then needs only 3.14 and does
  not download Catch2.


## Earlier releases

See the "Notable release history" table in [docs/api_changes.md](docs/api_changes.md).
