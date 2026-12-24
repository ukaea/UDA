# Changelog

This file lists what to check when upgrading. The client API and ABI changes are listed in
[docs/api_changes.md](docs/api_changes.md), and each release's full notes are its GitHub release text.

<!-- set version/date at tag -->
## 2.10.1 (unreleased)

- The client and server check the counts, sizes and structure layout in what they receive before using them. A message
  that is not consistent is refused with an error, and so is a reply with fewer data blocks than requests.
  This includes a structure definition whose fields overlap, and an array whose shape has more elements than its count.
- A request whose structured data or XML document cannot be received now fails with an error. The client had returned a
  handle without the data, with the error only on the handle. This includes data passed between servers as a file: a file
  that arrived incomplete was taken as whole.
- Structured data that is refused as nested too deeply no longer lowers the depth allowed afterwards.
- Several put requests in one message are each received with their own data. The server had given all of it to the first.
- Requests in one batch whose plugins give the same name to structures with different layouts each get their own data. The
  later ones had been read with the first layout, and gave wrong values with no error. This needs only the server upgraded.
  Replies to batches of structures are smaller, because each structure is sent with the types of its own request only.
  For netCDF groups, the names of the structure types are now the same in a batch as in separate requests. When a name
  occurred again in a later request, a number was added to it (`g_0`), which C and C++ clients can see. The names of the
  groups and variables themselves do not change.
- Reading a structure field of a type that UDA does not transfer in structures is an error. The types are `long`,
  `unsigned long`, `COMPLEX`, `DCOMPLEX` and, for a field held by value, any type the plugin did not declare. The field never had the server's value:
  it held whatever was in memory. Now it is zero, `getNodeStructureComponentData()` and the functions that convert a field
  return null and record an error, and pyuda raises `FieldNotReceivedError` (also an `AttributeError`) when the field is
  read. Receiving the structure and reading its other fields work as before. The server logs one warning for each such
  field it sends. C code that casts the structure must not use the field. In a plugin, use `long long`.
- **On macOS, a structure with an `unsigned long long` field is refused with an error** (code 720) that names the
  structure and the field. The server refuses to send it to any client, and the client refuses it from any server. A
  macOS server has always left the field out without saying so, and a macOS client has never read it, so a macOS client
  of a Linux server could get wrong values in the fields after it. This applies to a field that is a scalar, an array or a
  pointer, to a `void` pointer to such data, and to a structure held within another. On Linux nothing changes.
  - What is lost: between two macOS peers the other fields of such a structure could be read before, and now cannot.
    This includes every netCDF enumeration, whatever its integer type, because UDA sends its values as
    `unsigned long long`. It also includes a netCDF group that holds an enumeration, or a variable, an attribute or a
    compound member of type `uint64`.
  - What still works: a `uint64` netCDF variable or attribute read by its own name, and the other variables of the same
    file read one by one. In a batch that collects errors, only the request for such a structure fails.
  - Use `long long` in the plugin, or read the data with a client on Linux from a server on Linux.
- Converting a structure's pointer field that has no data to `float`, `double` or `short` returns null. The client had
  stopped with a memory error.
- Releasing a structured result that was the last one selected with `setIdamDataTree()`, as the C++ and Python wrappers do
  for each result, no longer affects later reads of other results.

Known issues:

- The fat client crashes when it reads structured data. Earlier versions do too. Read it through a server.
- `UDA::get()` cannot return structured data from another server: the request fails with "Unknown package Type control
  option". Earlier versions do too. Request the data from that server directly.
- A structure field that is a pointer to a type the plugin did not declare is null at the client, with no error there.
  The server logs a warning. Declare the type in the plugin.
- `newoffset()` and `defineField()` place `long`, `unsigned long` and `unsigned long long` fields on multiples of 4 bytes,
  where a C compiler on 64-bit Linux and macOS uses 8. After an `int`, the description then does not fit the C structure,
  and the field and those after it are sent with wrong values. In the plugin, take each offset from `offsetof`, or put the
  8-byte fields first in the structure. `long long` is not affected.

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
- `install_plugin install NAME` and `uninstall NAME` now add or remove only that plugin's lines, copied
  unchanged from its `udaPlugins_NAME.conf`, and leave every other line and comment of `udaPlugins.conf` as
  it was. The 2.9.3 script rewrote every entry with fields 6 to 8 set to `1, 1, 1` (interface version 1,
  cacheable, public) and dropped the comments: if a registry was ever edited with it, check the interface
  version, cache permission and public use of each entry (`BYTES`, `HELP` and `UDA` are interface version 2).
  `uninstall` also removes the alias entries the plugin's file added, unless they were edited.
- A request to a registered plugin whose library could not be loaded fails with 999 ("Plugin NAME is
  registered but could not be loaded …; see server log"; for a library built against another UDA version,
  a message telling you to rebuild it), where 2.9.3 returned empty data and no error.
- `UDA_PLUGIN_FAIL_ON_LOAD` is read as a boolean: 0/false/no/off turn it off, and unset or empty leaves
  it off. 2.9.3 turned it on for any value, including `0`.
- A plugin called with interface version 1 that uses plugin logging or claims gets one warning in the server log
  per plugin per server process. Register it as version 2 in the sixth field, rebuilding it with
  `INTERFACE_VERSION 2` first if it was built for version 1. The library's own logging on a plugin's behalf can
  also raise the warning.

**Session abort.**
- When a 2.10 client cancels a request, its server process exits at once with status 151. Custom
  systemd units need `SuccessExitStatus=0 151`; the installed `uda@.service` has it.
- `UDA_SERVER_SESSION_ABORT=0` turns it off. A value that is not a boolean also turns it off, with a
  warning. An empty value counts as unset, so abort stays on.
- A cancel that returns 1 while a get is waiting for its reply now always ends that get with
  `UDA_REQUEST_CANCELLED` (`CancelledException` in pyuda). Before, a cancel arriving as a get began could return 1
  and the get still complete. A cancel that lands after the reply has been read, as the get returns, can still
  return 1 while the get returns its data; the next get opens a new connection.

**TLS and authentication.**
- Clients verify the server's hostname on mutual-TLS connections too. A client that connects by an alias
  or an IP address not in the server certificate fails after the upgrade. Only
  `UDA_CLIENT_TLS_VERIFY_HOSTNAME=0` (or `false`, `no`, `off`) turns the check off.
- `-DSSLAUTHENTICATION=ON` now means TLS plus OIDC (libcurl, jwt-cpp and toml++). For TLS only, build
  with `-DENABLE_TLS=ON`.
- A misspelt `UDA_SERVER_TLS_MODE` or `UDA_CLIENT_TLS_MODE`, or `UDA_SERVER_AUTHENTICATION` on a server
  built without OIDC, refuses every connection.
- A server whose `UDA_SERVER_SSL_AUTHENTICATE` (the older switch, read only when `UDA_SERVER_TLS_MODE` is not
  set) holds text that is not a boolean now refuses every connection, as a misspelt `UDA_SERVER_TLS_MODE`
  does, with a message in the server log. 2.9.3 and the earlier 2.10 builds read it as off and served in the
  clear. `1`, `true`, `yes`, `on` (any case) still mean TLS on, `0`, `false`, `no`, `off` still mean off, and
  unset or empty is still off. What changes: `y`, `n`, `t`, `enable`, `disable`, `01`, `2` and a value with a
  space round it. The client's `UDA_CLIENT_SSL_AUTHENTICATE` is unchanged.
- The client sends its token once per connection, in the handshake. The server never keeps a token or
  passes it to plugins.
- A refused client is told a fixed sentence ending `[reason=<REASON_CODE>]`. The detail is only in the
  server's `refused_requests.log`.
- While `UDA_AUTH_TOKEN` is set, the client does not use its file cache. An empty `UDA_AUTH_TOKEN` counts
  as unset: no token is sent and the cache stays in use.
- After a 706 (token expired) the client closes the connection, and the next request reconnects with the
  token `UDA_AUTH_TOKEN` then holds.
- An identity provider on a private CA: instead of installing the CA system-wide, you can name it with
  `UDA_SERVER_OIDC_CA_BUNDLE` (or `ca_bundle` per provider, which wins). It replaces the system trust store
  for that provider's fetches. A missing or unreadable file does not stop the server starting: every bearer
  token is refused with 701, and the path appears only in the server log. Check that a token is accepted
  after setting it. Use an absolute path that untrusted users cannot write to.
- Claim policy (`UDA_SERVER_OIDC_REQUIRED_CLAIMS`, `required_claims`): a value with no rules, such as `;` or
  blanks, counts as not set. A provider needs an audience (with audience verification on), a legacy Keycloak
  client id or at least one rule; otherwise the configuration is refused (701). `path:exists:value`, and a rule
  ending in `:`, are refused when the configuration is loaded (701). Rules replace the legacy
  `azp == client id` check: add `azp:equals:<client id>` to keep it. See
  [docs/authentication.md](docs/authentication.md).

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
- If you upgrade the server first, 2.9.x clients see the data changes too: compressed axes reach them
  exactly or uncompressed (some transfers are larger), and the server-side subsetting, `get_scalar` and
  44/45 changes apply to them.
- `get_scalar` reduces a rank-1 result only when its axis is all zero. An axis that varies (0, 1, 2, …)
  is kept.
- Subsets: `[0:10:3]` returns four values with a four-point dimension (2.9.3 gave a three-point
  dimension); rank-2 subsets along dimension 0 return correct values; a zero stride or an out-of-range start is an error;
  an out-of-range end is clamped; a malformed subset fails the request. The subsetting code now handles value
  subsets (compared in double precision, with `!=` dropping exact matches and `!~=` the nearest value), but no
  request syntax reaches it yet: bracket subsets take indices only, and the server-side `SUBSET` function and
  XML subset actions refuse a value operation with an error, so a value subset is still an error to a client.
- A bracket subset component `*` selects the whole of its dimension, as `[:]` does: `[*]`, `[*,3]` and `[2:5,*]`.
  In earlier 2.10 release candidates `[*]` returned only the first element (no error); 2.9.3 failed the request.
  A 2.9.3 server still fails it, so a new client talking to a 2.9.3 server gets that failure; a 2.9.3 client
  talking to a 2.10 server gets the whole dimension.
- When a signal has separate upper and lower errors, a subset returns the lower errors of the selected
  elements. Before, they were returned unsubset, so a client got the lower errors of the first elements, not
  of the ones it asked for (and the server could fail when only the dimension had lower errors).
- `UDA_DOWNLOADABLE_PATHS` matches whole path components: `/data` no longer allows `/data2`.
- A bound or stride beyond the `int` range in a slice is saturated, not truncated: `[0:10:4294967297]` selects
  one element, where 2.9.3 truncated the stride to 1 and returned the whole range. A stride at least as long
  as the range selects one element (the first, or the last for a negative stride): `[0:10:100]` returns `[0]`
  with a one-point dimension (2.9.3 returned the value with an empty dimension).
- A 2.9.3 server compresses a descending `unsigned int` or `unsigned long` dimension of four or more points
  (for example `10, 9, 8, 7, 6`) with a step that has wrapped round. A 2.10 client checks the model and fails
  the request with error 44 (`UNCOMPRESS_INVALID_MODEL`). Upgrade the server: a 2.10 server compresses these
  dimensions exactly. See [docs/protocol/protocol-11.md](docs/protocol/protocol-11.md).

**pyuda.**
- `cancellable=True`: the native free of a result is deferred until the request has returned, raised or been
  cancelled. While it is in flight, other threads may only release references, use numpy arrays they already
  hold and call `Client.cancel()`; anything else, including reading an earlier result or anything obtained from
  one, starting another request, `close_connection()`, `reset_connection()` or setting a client property, is
  unsupported (PyUDA raises `ClientException` when it detects such a read, but does not guarantee to). The
  handle-reuse client properties and free-threaded Python builds are not supported at all. See
  [docs/wrappers/python.md](docs/wrappers/python.md).
- After a parent process has used the connection, any call in a forked child raises
  `pyuda.ClientException`. Make the first request in the workers, or use the `spawn` or `forkserver`
  start methods.
- `get_property('altrank')` returns an `int`, and `altdata` is a boolean flag.
- `Client.test_connection()` makes its request from a separate Python interpreter;
  `test_tcp_connection()` is a TCP-only check.

**Limits and robustness.**
- A subset's bounds and stride are checked before it is applied (see the subset entries above).
- An operation of the server-side `SUBSET` function, or of an XML subset action, that is not a supported form or is
  not a whole number that fits is refused with an error reply, and the connection goes on serving requests.
- Request text that does not fit the fixed field it is copied to is refused with an error, not written past the end of
  the field, and nothing is truncated. This covers a bracket subset with more components than the maximum rank
  (`UDA_MAX_DATA_RANK`) or with text longer than its field; an XML subset action with more operations than that; the
  function name, the substituted source, and on the server-side `SUBSET` function and in XML subset, composite,
  documentation and calibration actions every name, signal, member, function, file, format, label, unit and
  description value (1023 characters is the longest that fits). An over-long function name or SUBSET/XML value is
  error 18000 (`SIGNAL_ARG_TOO_LONG`) and an over-long substituted source 18001 (`SOURCE_ARG_TOO_LONG`).
- The client refuses a server reply whose error stack holds more than 30 records (`UDA_MAX_ERRORS`): the
  decode fails. A conforming server never sends more.
- `idamClientAPI()` and `idamClientFileAPI()` refuse a source argument that does not fit the request (for the
  latter, `format::` plus the file name) before connecting. They return `-18001` (`SOURCE_ARG_TOO_LONG`)
  with an error recorded. (2.9.3 truncated the file name silently when `idamClientFileAPI()` was given a
  format.)
- If a plugin fails after setting the rank of its result but before allocating the dimensions, the server
  reports the plugin's error to the client.
- Server-side expansion of `$NAME` in a request path (the `BYTES` plugin's `path` argument, and file-format
  requests such as `$MAST_DATA/30420/my_data.nc`) still takes the variable from the server's environment, and
  gives the same path as before for every path that gave a usable one before, including `$NAME/x` and
  `/mnt/$NAME/x` with an absolute value, and `/mnt$NAME/x`. A path that does not fit in 1023 characters once
  expanded is refused with error 18001 (`SOURCE_ARG_TOO_LONG`). Where the result differs from 2.9.3,
  2.9.3 gave a different path:
  - a variable that is not set, and a `$` with no name (`$`, `$/x`), are left in the path as written (2.9.3
    dropped the `$`); a variable that is set but empty is expanded (`/mnt/$EMPTY/x` gives `/mnt//x`);
  - every variable in the path expands, and a variable may stand at the end of a path (2.9.3 did not expand
    these);
  - after other text, a relative or empty value is joined as written (`/mnt/$REL/x` gives `/mnt/relative/dir/x`;
    2.9.3 kept the variable's name in the path).
- A `BYTES` `path` argument of 1024 characters or more is refused with error 18001 (2.9.3 cut it to 1023
  characters, so the file was reported as not found). The stock client can send a path of that length.
- A string field of a request or reply (a path, a signal name, an error message) that arrives with as many
  characters as the array it is stored in (1024 for most) is now refused by the receiver, which used to accept
  it. A UDA client or server never sends one: a field holds at most one character fewer than its size, for the
  terminator. Character arrays inside structures sent as structured data are not affected: one that fills its
  array with no terminator is transferred as before. A longer string is refused or, for a two dimensional
  array, cut to the row.
- Received structured data is validated more strictly: counts, ranks and sizes are checked before they are used, the
  definition of a received structure must be consistent (every field lies within the structure), and a message that
  fails these checks is refused. A client or server that sends well-formed structured data is not affected.
- A path refused by `BYTES` (outside `UDA_DOWNLOADABLE_PATHS`) is reported to the client as the client wrote it
  (`Bad Path Provided $MAST_DATA/…`), not as expanded on the server; the server log still has the expanded
  path. An external user is refused before the path is looked at.
- When plugin output goes to a temporary file (`idamPLUGINXXXXXX` in `UDA_PLUGIN_REDIRECT_DIR`, default `/tmp`;
  not when `UDA_PLUGIN_REDIRECT_FILE` is set), the name is removed as soon as the file is open on Linux and
  macOS, so a session ended by a client cancel (status 151) leaves nothing behind. Files left by earlier
  versions can be deleted when no older server is running.
- `refused_requests.log` and `auth.log` are opened close-on-exec, so processes the server starts do not
  inherit them.

**Deprecations.**
- `wrap_string()` in the installed header `clientserver/xdrlib.h` is deprecated and will be removed at the
  next ABI break (3.0). It has no caller in UDA and no stated buffer size. Use `WrapXDRString()` or
  `WrapXDRFixedString()`, which take the limit. The function itself is unchanged.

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
  only for static linking (OpenSSL, fmt, libxml2) are in `Libs.private`, with the `-L` directories they were
  found in (so static linking finds Homebrew's OpenSSL on macOS): static consumers must
  add `--static`. If you took the libxml2 include path or fmt from `uda-client`, use their own modules.
  Cap'n Proto builds have a `uda-serialisation` module for the serialisation API, and no longer give every
  `uda-client` consumer Cap'n Proto's flags (2.9.3's `Requires: capnp`): if your code uses Cap'n Proto
  headers itself, ask for `capnp` directly. memcached, client2 and server2 are not built in 2.10. When
  shared libraries are built, `-shared` variants (`uda-client-shared` and so on) list only the shared libraries.
- Installed headers: `server/pluginInterface.h` (host functions, `extern "C"`) is new; `udaGetData()` takes
  an opaque `const AUTH_PAYLOAD*`, so no installed header needs nlohmann/json.
- The Java wrapper is no longer built by default.
- memcached support and the experimental client2/server2 are disabled in 2.10: `-DNO_MEMCACHE=OFF` and
  `-DENABLE_SERVER2=ON` fail at configure, client2 is not built or installed, and defining `UDA_CLIENT2`
  before including `uda.h` is an `#error`. A site that used a memcached cache gets no cache. The client
  file cache (`FILE_CACHE`) is write-only: leave it unset.
- CMake 3.14 or newer is required; the unit tests need 3.16 and the `.deb` needs 3.20.
  `-DUDA_BUILD_TESTS=OFF` (default `ON`) skips the tests, so a server build then needs only 3.14 and does
  not download Catch2.


### Known issues in 2.10.0

- **The TLS server has no handshake timeout.** A peer that connects and sends nothing, or stalls mid-handshake,
  holds that connection's server process for as long as it keeps the connection open; 2.9.3 is the same. Peers
  from a few addresses can use up the 100 connections allowed as packaged (30 per address). Restrict the TLS port
  by firewall and keep the packaged limits. A server process that has logged no request for a long time may be
  such a connection; killing it frees its slot (and ends the session if it was a real client). Plain-TCP servers
  drop a silent peer after 10 minutes, but a peer that sends slowly, or asks for a long timeout, can hold a
  process in the same way.

## Earlier releases

See the "Notable release history" table in [docs/api_changes.md](docs/api_changes.md).
