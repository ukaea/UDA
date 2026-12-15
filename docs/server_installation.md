---
layout: default
title: Server Installation
has_children: true
nav_order: 2
---

# UDA server installation
{:.no_toc}

## Contents
{:.no_toc}
1. TOC 
{:toc}


## Prerequisites

| Name              | Minimum Version          |
|-------------------|--------------------------|
| C++ compiler      | c++17 compliant compiler |
| CMake             | 3.14 (3.16 to build the tests, which fetch Catch2: configure with `-DUDA_BUILD_TESTS=OFF` to build without them on 3.14; 3.20 to build the `.deb`)  |
| Boost             | 1.65                     |
| OpenSSL           | 1.1.1 or later (3.x supported) |
| pkg-config        | 0.29                     |
| libXML2           | 2.10                     |
| Capnproto         | 0.10                     |

## Supported OSs

The UDA server can been build on Linux and macOS. Note that the server will not run on Windows; only the client installation is supported. 

## Installing the Linux packages

UDA can be installed from a single binary package: an `.rpm` on Rocky Linux and RHEL 8, and a `.deb` on Ubuntu 24.04.
Each package holds everything: the server, the client and its command-line tool, the libraries and headers, the
bundled plugins, and the configuration files. There are no separate component packages.

### Rocky Linux 8

The package needs Cap'n Proto and fmt libraries that only EPEL provides, so enable EPEL first. Without it, `dnf`
reports that nothing provides `libcapnp.so.0.7.1`, `libfmt.so.6` or `pkgconfig(fmt)`.

```sh
sudo dnf install epel-release
sudo dnf install ./uda-*.rpm
```

### RHEL 8 (untested)

RHEL does not ship `epel-release` itself. Install it from the EPEL site, then the package:

```sh
sudo dnf install https://dl.fedoraproject.org/pub/epel/epel-release-latest-8.noarch.rpm
sudo dnf install ./uda-*.rpm
```

Some EPEL packages also need the CodeReady Builder repository; enable it if `dnf` still reports missing dependencies.

### Ubuntu 24.04

```sh
sudo apt install ./uda_*.deb
```

`apt` installs the system libraries the package depends on.

### What the packages install

The paths are those of a package built with the `SYSTEM` layout and prefix `/usr`:

| Path | Contents |
|:-----|:---------|
| `/usr/bin` | `uda_server`, `uda_cli`, `install_plugin` |
| `/usr/lib64` (RPM), `/usr/lib/<multiarch>` (DEB) | the UDA libraries; plugins under `uda/plugins` |
| `/usr/include/uda` | headers |
| `/etc/uda` | `udaserver.cfg`, `xinetd.conf`, `udagenstruct.conf`, `README.md`, `launchd.udaserver.plist` (unused on Linux), `machine.d/`, the plugin registry `plugins/udaPlugins.conf`, `plugins/udaPlugins.test.conf` (the same plus the test plugins) and one `udaPlugins_<NAME>.conf` per bundled plugin, `plugins.d/` |
| `/usr/libexec/uda` | `udaserver.sh`, the script that each connection runs, and `rc.uda` |
| `/usr/lib/systemd/system` | `uda.socket` (port 56565) and `uda@.service` |
| `/usr/lib/sysusers.d/uda.conf` | creates the `uda` service user and group |
| `/usr/lib/tmpfiles.d/uda.conf` | creates `/var/log/uda` and `/run/uda` |

- **Service user.** The package creates a `uda` system user and group (through `systemd-sysusers`, which needs
  systemd) when it is installed, and leaves them in place when the package is removed. The units and the xinetd file
  run the server as `uda`. A source build uses `UDA_SERVICE_USER` to run as an existing user instead; the package then
  creates no user.
- **Service units.** Installing the package does not enable or start a listener. To use systemd or xinetd, follow
  [Running the server](#running-the-server): the unit files are already in `/usr/lib/systemd/system`, and the xinetd
  file is `/etc/uda/xinetd.conf`. Edit a copy of a unit in `/etc/systemd/system` rather than the file in
  `/usr/lib/systemd/system`, which the next package upgrade replaces.
- **Log and runtime directories.** The package creates `/var/log/uda` and `/run/uda` (the server's `/var/run/uda`),
  owned by `uda:uda`, on installation and again at each boot, through `systemd-tmpfiles`. If you installed a
  pre-release package, these may still belong to root: run `chown -R uda: /var/log/uda /run/uda` once.
- **Configuration files.** Everything under `/etc/uda` is a configuration file of the package, so an upgrade does not
  discard your edits:
  - `.rpm` (`%config(noreplace)`): an upgrade keeps a changed file and writes the new version beside it as
    `<file>.rpmnew`. On removal, a changed file is kept as `<file>.rpmsave`.
  - `.deb`: an upgrade asks before replacing a changed file (with `--force-confold` it keeps yours and writes the new
    one as `<file>.dpkg-dist`). `apt remove` leaves the files in place; `apt purge` deletes them.
- **TLS keys.** The server reads its certificate and private key as `uda`. Make the key `root:uda` with mode `0640`,
  in a directory that is `root:uda` and `0750`; see [Deploying UDA with TLS and OIDC
  authentication](/UDA/authentication-deployment). A key readable only by root makes every TLS connection fail.
- **Test plugins.** `TESTPLUGIN`, `LEGACYTEST` and `TEMPLATEPLUGIN` are installed, but `/etc/uda/plugins/udaPlugins.conf`
  does not register them, so a default server does not run them. To test the basic functionality of a server, either
  point `UDA_PLUGIN_CONFIG` at `/etc/uda/plugins/udaPlugins.test.conf` (the default registry plus the test plugins; set
  it in `/etc/uda/machine.d/<host>.cfg` or `udaserver.cfg`), or register one with `install_plugin install TESTPLUGIN`
  and remove it again with `install_plugin uninstall TESTPLUGIN`. On a site that has added its own plugins prefer
  `install_plugin`: `udaPlugins.test.conf` is a snapshot of the default registry, so pointing `UDA_PLUGIN_CONFIG` at it
  leaves out the site's own plugins.
- **Upgrading a kept `udaPlugins.conf`.** A `udaPlugins.conf` you edited is kept on upgrade (the new one is written as
  `udaPlugins.conf.rpmnew`, or offered as `.dpkg-dist`), and it keeps its old lines. Merge the new file in: the test
  plugins are no longer registered by default (remove their entries), and the registration of other bundled plugins
  changed. The sixth field (index 5, the interface version) of `HELP`, `BYTES` and `UDA` is now 2, and a line left at the old
  value registers the plugin as a version 1 plugin.

### Supported distributions

The `.rpm` is install-tested on Rocky Linux 8 (arm64) and the `.deb` on Ubuntu 24.04 (arm64); x86_64 packages are
built but not yet install-tested (RHEL 8 is expected to match Rocky 8 but
has not been tested). The packages are built without Landlock; for trust store access under Landlock in a source
build (`ENABLE_LANDLOCK=ON`), see [Identity provider over
HTTPS](/UDA/authentication-deployment#identity-provider-over-https).

## Building UDA

Note that the most up-to-date build script will be the one used for testing in the github CI tests [here](https://github.com/ukaea/UDA/blob/release/2.8.0/.github/workflows/cmake.yml). This will contain the relevant buld steps for Ubuntu and MacOS. There are also some dockerfiles available [here](https://github.com/ukaea/UDA/tree/release/2.8.0/docker) which will show the build steps for some other Linux flavours. 

**Clone the repo**

```bash
git clone git@github.com:ukaea/UDA.git
```

**Build configuration**

CMake configuration options. The defaults are those set in the CMake files; options marked *(cache)*
are cache variables rather than `option()` switches.

|Option | Default | Description |
|------|-----------|-------------|
|BUILD_SHARED_LIBS:BOOL | OFF | Build shared libraries. A build of the client and server together (`CLIENT_ONLY=OFF`, the default) needs `ON`: configuration stops otherwise.|
|CMAKE_INSTALL_PREFIX:PATH | CMake's default (`/usr/local` on Unix) | Install path prefix, prepended onto install directories.|
|UDA_INSTALL_LAYOUT:STRING | LEGACY | Installation layout. `LEGACY` preserves the prefix-local UDA tree; `SYSTEM` uses GNU system directories and places configuration under `/etc/uda`.|
|UDA_BUILD_TESTS:BOOL | ON | Build the tests in `test/`. They fetch Catch2 (which needs CMake 3.16) even with `UDA_FETCH_DEPENDENCIES=OFF`; the package builds in `docker/` turn them off. In a `CLIENT_ONLY` build the client unit tests are `UDA_CLIENT_UNIT_TESTS`, which is also gated by `UDA_BUILD_TESTS`. |
|UDA_INSTALL_PKGCONFIG:BOOL | ON on Unix; OFF on Windows | Install legacy Unix pkg-config compatibility metadata. CMake package exports are always installed.|
|UDA_INSTALL_SYSTEMD_UNITDIR:PATH | lib/systemd/system | `SYSTEM` layout only. Systemd unit directory, relative to the install prefix or absolute.|
|UDA_INSTALL_TMPFILESDIR:PATH | lib/tmpfiles.d | `SYSTEM` layout only. systemd-tmpfiles configuration directory.|
|UDA_INSTALL_SYSUSERSDIR:PATH | lib/sysusers.d | `SYSTEM` layout only. systemd-sysusers configuration directory.|
|UDA_SERVICE_USER:STRING | empty: `uda` for the `SYSTEM` layout, otherwise the user who configures the build | User the installed server services run as.|
|CMAKE_BUILD_TYPE:STRING | empty (CMake's default) | Choose the type of build, options are: None Debug Release RelWithDebInfo MinSizeRel ...|
|UDA_SERVER_HOST:STRING | `hostname` | define hostname in server configuration files|
|UDA_SERVER_PORT:STRING | 56565 | define port number in server configuration files|
|CLIENT_ONLY:BOOL | OFF | Only build UDA client|
|UDA_CLIENT_UNIT_TESTS:BOOL | OFF | Build the client-side unit tests in a `CLIENT_ONLY` build (also needs `UDA_BUILD_TESTS`)|
|SERVER_ONLY:BOOL | OFF | Only build UDA server|
|ENABLE_SERVER2:BOOL | OFF | Removed in 2.10: `uda_server2` is not built, and `-DENABLE_SERVER2=ON` is an error|
|ENABLE_CAPNP:BOOL | OFF | Enable Cap’n Proto serialisation|
|NO_MEMCACHE:BOOL | ON | Memcached support is disabled in 2.10: this stays `ON` (`-DNO_MEMCACHE=OFF` is an error)|
|ENABLE_TLS:BOOL | OFF | Enable TLS transport encryption (needs OpenSSL 1.1.1 or later)|
|ENABLE_OIDC_AUTH:BOOL | OFF | Enable OIDC bearer-token authentication. Turns on `ENABLE_TLS`, and needs libcurl, jwt-cpp and toml++. See [Authentication]({{ '/authentication' | relative_url }}).|
|SSLAUTHENTICATION:BOOL | OFF | Legacy name, now the same as `ENABLE_OIDC_AUTH` (TLS plus OIDC). Before 2.10 it meant TLS only: use `ENABLE_TLS` for that.|
|ENABLE_LANDLOCK:BOOL | OFF | Linux only, experimental. Enforce a Landlock filesystem policy in the server; see [Linux filesystem restrictions with Landlock](#linux-filesystem-restrictions-with-landlock).|
|UDA_FETCH_DEPENDENCIES:BOOL | ON | Download pinned copies of the header-only dependencies (nlohmann/json, and with OIDC jwt-cpp and toml++) that the system does not provide. `OFF` requires system packages.|
|UDA_NLOHMANN_JSON_VERSION, UDA_JWT_CPP_VERSION, UDA_TOMLPLUSPLUS_VERSION:STRING | 3.11.3, v0.7.2, v3.4.0 | Versions fetched when `UDA_FETCH_DEPENDENCIES` is on and the system has none.|
|LOGGING_BACKEND:STRING | FILE | Logging backend, `FILE` or `SYSLOG`|
|BUILD_PLUGINS | unset: bytes, ctortest, help, legacytest, template, testplugin and uda | Semicolon-separated list of the plugin directories under `source/plugins` to build. `ctortest` is a test plugin that is never installed.|
|UDA_LEGACY_PLUGIN_API:BOOL | ON | Build `libuda_plugins_legacy`, the deprecated plugin API (to be removed in 3.0)|
|NO_WRAPPERS:BOOL | OFF | Don't build any UDA client wrappers (this also skips the CLI, which needs the C++ wrapper)|
|NO_CLI:BOOL | OFF | Don't build UDA CLI (it needs the C++ wrapper and is skipped when NO_WRAPPERS or NO_CXX_WRAPPER is set)|
|UDA_CLI_BOOST_STATIC:BOOL | OFF | compile commandline interface with static boost libraries|
|NO_CXX_WRAPPER:BOOL | OFF | Don't build C++ wrapper (this also skips the CLI)|
|NO_IDL_WRAPPER:BOOL | OFF | Don't build IDL wrapper|
|FAT_IDL:BOOL | OFF | Build IDL wrapper using fat-client|
|NO_JAVA_WRAPPER:BOOL | ON | Don't build Java wrapper|
|NO_PYTHON_WRAPPER:BOOL | OFF | Don't build Python wrapper|
|FAT_TESTS:BOOL *(cache)* | OFF | Build the tests that use the fat client (not in `CLIENT_ONLY` builds)|
|UDA_TEST_TIMEOUT_SCALE:STRING *(cache)* | 1 | Integer multiplier for the timeouts of tests that start a server, for slow builds such as sanitizers|

```bash
export UDA_ROOT=/usr/local
cmake -Bbuild -H. -DBUILD_SHARED_LIBS=ON -DCMAKE_INSTALL_PREFIX=$UDA_ROOT -DCMAKE_BUILD_TYPE=Release
```

For a system installation or a staged RPM/DEB filesystem, select the system
layout explicitly:

```bash
cmake -Bbuild -H. \
    -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DUDA_INSTALL_LAYOUT=SYSTEM \
    -DCMAKE_BUILD_TYPE=Release
```

Selecting the layout only controls install destinations. It does not select a
package generator or otherwise change the build workflow.

`SYSTEM` honors `CMAKE_INSTALL_LIBDIR` (including `lib64` and multiarch paths).
Systemd units use the separate `UDA_INSTALL_SYSTEMD_UNITDIR`, defaulting to
`lib/systemd/system` relative to the install prefix. Set it to an absolute or
prefix-relative path when a distribution requires a different location.
The plugin helper accepts `--config-dir` to override its configured plugin
configuration directory.

The services run as `UDA_SERVICE_USER`. For `SYSTEM` the default is a dedicated
`uda` system user, which the DEB and RPM packages create on install from a
systemd-sysusers entry (`UDA_INSTALL_SYSUSERSDIR`, default
`lib/sysusers.d/uda.conf`; removing the package leaves the user in place). Run
`systemd-sysusers uda.conf` after a plain `cmake --install`. Set
`UDA_SERVICE_USER` to run as an existing user instead; nothing is created then.
Other layouts default to the user who configures the build, as before. On Linux,
`SYSTEM` also installs a systemd-tmpfiles entry (`UDA_INSTALL_TMPFILESDIR`,
default `lib/tmpfiles.d/uda.conf`) that creates the log and runtime directories,
owned by the service user; the DEB and RPM packages apply it on install. Run
`systemd-tmpfiles --create uda.conf` after a plain `cmake --install`. The server
reads its configuration, certificates and TLS private key as the service user: give
the key to it (`chown root:uda`, mode `0640`, and its directory `root:uda`, `0750`),
as described in [authentication deployment](authentication-deployment.md).
With prefix `/usr`, configuration is under `/etc/uda`, scripts under
`/usr/libexec/uda`, and logs under `/var/log/uda`. The runtime directory follows
GNUInstallDirs' `CMAKE_INSTALL_RUNSTATEDIR`.

**Build**

```bash
cmake --build build
```

**Install**

```bash
cmake --install build
```

## Running the server

There are currently two main options to run the server as a system service, either using xinetd or systemd as super-server daemons. It's also possible to run a test server manually using xinetd, but this is more for testing and debugging and will be covered in the [development]({{ '/development' | relative_url }}) section of the docs. 

Note that concurrent connections are managed by spinning up a new instance of the server process for each new client process. All the listener options listed here will have configurable options to control how many concurrent connections can be permitted at any one time, both as a total number of connections and the acceptable number from any single source (IP address).

The server process launched for each request is the `udaserver.sh` script in the `etc` subdirectory. This script loads a companion configuration file `udaserver.cfg` and then launches the uda server binary (`/bin/uda_server`).

Specifying the port number on which to listen for new connection requests is also done in the configuration file for the system service; the details will be covered for each specific listener below. 

### systemd

The systemd files will be automatically configured as part of the uda server build process and will be installed to the `etc` subdirectory in the uda install location. Note that the maximum connections options are set in the `uda.socket` file and the path to the script for launching a new server is set in the `uda@.service` file.

Setting the port number is done in the `uda.socket` file in the Socket.ListenStream field.

Finally, the service can be started as follows:

```sh
sudo cp <install_dir>/etc/uda.socket <install_dir>l/etc/uda@.service /etc/systemd/system
sudo systemctl start uda.socket
sudo systemctl enable uda.socket
```

### xinetd
The xinetd configuration file `xinetd.conf` will be installed to the `etc` subdirectory in the uda install location. This file can be used to set the maximum connection limits and the port number.

Copy this configuration file into `/etc/xinetd.d` and start (or restart) the xinetd system service to deploy. It can be a good idea to rename it to something more descriptive when moving, e.g. `uda` instad of `xinetd.conf`.

```sh
cp <install_dir>/etc/xinetd.conf /etc/xinetd.d/uda
sudo systemctl start xinetd
sudo systemctl enable xinetd
```

### launchd
The launchd configuration file `launchd.udaserver.plist` will be installed to the etc subdirectory in the uda install location. The `SockServiceName` key in this file defines what the port number will be (56565 by default). 

Copy the plist file to the MacOS LaunchAgents directory and start the super-server as shown below. 

```sh
cp <install_dir>/etc/launchd.udaserver.plist ~/Library/LaunchAgents/.
launchctl load ~/Library/LaunchAgents/launchd.udaserver.plist
launchctl start udaserver
```

You can stop as follows:

```sh
launchctl stop udaserver
launchctl unload ~/Library/LaunchAgents/launchd.udaserver.plist
```


### Aborted sessions

A client can abort its session while a request is in progress (see
[cancelling requests]({{ '/client_usage#cancelling-requests' | relative_url }})). The server process
then exits straight away, wherever it is, including inside a plugin, with exit status
`128 + SIGURG` (151 on Linux, 144 on macOS), and sends SIGTERM to the child processes
started by plugins. Buffered log output of that request may be lost.

- systemd: the installed `uda@.service` has `SuccessExitStatus=0 151`, so aborted
  instances are not reported as failed. Edit it if you want them visible to monitoring
  (macOS servers exit with 144).
- The server writes `UDA server: session aborted by client` to standard error before it exits.
- xinetd: with `log_on_success += EXIT`, aborted sessions are logged as
  `EXIT: uda status=151`.
- Every aborted request reconnects, which counts towards the connection limits for
  the client's host (xinetd `cps` and `per_source`, systemd `MaxConnectionsPerSource`).
- Connection limits: repeated cancel-and-retry multiplies servers, up to xinetd `per_source`
  and `cps` (a shared service is deactivated for 10 s when `cps` is exceeded) and systemd
  `MaxConnectionsPerSource`.
- Through SSH tunnels and TCP proxies (nginx, HAProxy) the urgent byte is not forwarded: the
  client returns but each aborted request leaves a server running until its plugin call ends, and
  retries add further servers.
- Sessions aborted before the server has installed its handler (during start-up, the TLS
  handshake or the client handshake) end with the normal start-up error status instead of 151.
  The server installs the handler once the handshake has succeeded, and only for a client that can
  abort a session (protocol version 11, UDA 2.10); for an older client a stray urgent byte is ignored.
- A plugin's own threads are not a way round the server's deferral: if one of them takes the abort
  signal, the server passes it to its own thread, which acts on it only after the request has been
  read or a put has been answered.
- `UDA_SERVER_SESSION_ABORT=0` (default `1`) turns session abort off: the server then ignores the
  urgent byte. A client's cancel still returns at once, but the server carries on with the request
  until the plugin returns or it finds the connection closed. Set it in `udaserver.cfg`
  (`export UDA_SERVER_SESSION_ABORT=0`) or the service's environment. Any other value than a boolean (1/0, true/false, yes/no, on/off) is logged as a
  warning and turns session abort off.
- A server also blocks the abort signal while it receives a request and, for a put, until it has
  sent the reply, so a put is never cut short and is reported as successful.
- Security: the abort is TCP urgent data, not part of the TLS stream. An on-path attacker who can
  inject a TCP segment with URG set can abort a session without breaking TLS (like a forged reset);
  puts are deferred as above. The message `UDA server: session aborted by client` goes to the
  server's original standard error.
- This needs the server to be started per connection, with the client socket on
  standard input, as xinetd, systemd and launchd do. If it cannot be set up, the
  server logs a warning beginning `Session abort disabled` and runs as before.
- An empty `UDA_SERVER_SESSION_ABORT` counts as unset, so session abort stays on. The boolean
  values are accepted in any case.

## Server configuration and logging

Currently, configuration options are loaded as environment variables in the uda server subprocess environment before the server binary is launched. There are 3 main categories of configuration files to be aware of. 

### Machine-specific configurations 

There is a directory in `<install_dir>/etc` called `machine.d` in which general configuration options for a specific domain can be set. The uda server will look for a file named after what the `dnsdomainname` command evaluates to on the current machine. This can be used to e.g. load environment modules on an HPC system or shared cluster. 

### General server-specific options 

Most general server options are set in `<install_dir>/etc/udaserver.cfg` including the debug level, the file locations of plugin-registration files, and to add the library locations of uda and any uda-plugin builds (as well as any other dependencies such as imas) to the LD_LIBRARY_PATH. 

Note that the UDA_LOG_LEVEL should Generally be set to ERROR for a production deployment. The DEBUG level will impose severe a performance penalty, but can be used to print some very verbose logs for each incoming request during server development.

##### UDA_PLUGIN_FAIL_ON_LOAD
When this is on, a plugin library that the server cannot load at start (it cannot be opened, lacks its entry point,
or is refused for its plugin ABI) is also recorded as UDA error 999, in addition to the server log entry. The error
names only the library's file name (and, for a missing entry point, the symbol); the details stay in the server log. It is off by default.

A request to a plugin that could not be loaded fails with error 999 and a message naming the plugin and library (for
a library built against another UDA version, telling you to rebuild it) whether this is on or off. When it is on, the recorded error also
fails the first request on each connection, whichever plugin that request is for, because the server loads its
plugins for each connection. Later requests on that connection are not affected.

- `0`, `false`, `no` and `off` (in any case) turn it off, and `1`, `true`, `yes` and `on` turn it on.
- Unset or empty leaves it off.
- Any other value turns it on and logs a warning.

UDA 2.9.3 turned it on for any value, including `0` and an empty value: a configuration that set `0` to turn it on
must now set `1`.

With `UDA_PLUGIN_LAZY_LOAD` on, it has no effect at start: libraries are not loaded then, and a plugin that cannot be
loaded is reported when it is first used. The server logs a warning if both are on.

**Example**
```sh
export UDA_PLUGIN_FAIL_ON_LOAD=1
```

##### UDA_DOWNLOADABLE_PATHS
This environment variable lists the files that clients may download through plugins that return file contents,
such as `bytes::read` and `bytes::size`. A requested path is allowed if it is one of the listed paths or lies
beneath one. Separate multiple paths with colons (`:`), as for `PATH` and the Landlock lists (on Windows, use
semicolons). If the variable is unset or empty, every request is rejected.

Requested paths and list entries are both resolved to their real location first, so symbolic links and `..`
cannot be used to escape the list, and a listed symbolic link refers to its target. Matching is by whole path
components: `/data` allows `/data/shot1` but not `/data2`. Entries must be absolute and must exist; empty,
relative and missing entries are ignored and logged as warnings.

On Linux and macOS, the `bytes` plugin opens the file first and then checks where the opened file actually is,
so a symbolic link swapped in during the request cannot redirect it. Only regular files are served; directories,
FIFOs and devices are rejected. Plugin authors should use `udaOpenDownloadableFile` from `plugins/utils.h` rather
than checking a name with `udaCheckAllowedPath` (or the legacy `check_allowed_path`) and opening it afterwards.

**Example**
```sh
export UDA_DOWNLOADABLE_PATHS="/srv/uda/data:/common/uda-scratch"
```

`UDA_ALLOWED_PATHS` is the older name for this variable and still works. It is used only when
`UDA_DOWNLOADABLE_PATHS` is unset or empty; if both are set, `UDA_ALLOWED_PATHS` is ignored and a warning is
logged. `UDA_ALLOWED_PATHS` keeps its original semicolon separator, so existing configurations work unchanged;
when renaming it to `UDA_DOWNLOADABLE_PATHS`, also change the separators to colons. A `;` left in
`UDA_DOWNLOADABLE_PATHS` is logged as a warning, and the entry it is part of matches nothing.

**Security Note**  
This controls what clients can *request*, which is different from what the server process can *open*. The
server must be able to read its own configuration, TLS certificates and private key, and system files, so do
not use `/` or any directory containing those. List only data directories. On Linux, the
[Landlock policy]({{ '/server_sandboxing' | relative_url }}) separately limits what the server process can open; it does not
replace this list.

### Linux filesystem restrictions with Landlock

UDA supports optional kernel-enforced filesystem restrictions through Landlock.
Landlock support is experimental in 2.10: enforcement has not been tested with real
service paths. Build with `-DENABLE_LANDLOCK=ON`. A Landlock build then enforces a policy that fails
closed: the server can only open paths in its read-only, read/write and execute
lists, and the shipped `udaserver.cfg` provides a starter policy to which you add
your data paths. A `udaserver.cfg` kept from 2.9.3 has no policy, so the server
cannot read even its plugin configuration, and on a kernel with Landlock ABI below 3
the server drops every connection. Read access does not grant execution permission. Set
`UDA_LANDLOCK=OFF` to disable enforcement.

See [Server sandboxing]({{ '/server_sandboxing' | relative_url }}) for configuration, examples,
limitations, Linux testing from macOS, and administrator-managed alternatives such
as systemd, AppArmor/SELinux, containers and Seatbelt.

### Plugin-specific options

Any configuration options for specific plugins will be stored in different files for each plugin in the `<install_dir>/etc/plugins.d` directory. This may be to set file paths for additional configuration files required by a plugin at runtime, to set a list of permissible filesystem locations a plugin is permitted to access (e.g. in the  bytes plugin), or to set memory limits on the size of data a plugin is allowed to cache. 

Refer to any plugin-specific documentation for more information on configuration options for a particular plugin.

## Configuring a server to accept authenticated connections only
UDA supports two kinds of authenticated connection: mutual TLS, where each client presents an X.509 certificate, and OIDC bearer tokens, usually over server-only TLS. See [Authentication]({{ '/authentication' | relative_url }}) for both, and [Deploying UDA with TLS and OIDC authentication]({{ '/authentication-deployment' | relative_url }}) for a staged rollout. For mutual TLS:

```sh
export UDA_SERVER_TLS_MODE=mutual
export UDA_SERVER_TLS_CERT="${UDA_ROOT}/etc/.uda/certs/<server_address>.pem"
export UDA_SERVER_TLS_KEY="${UDA_ROOT}/etc/.uda/keys/<server_address>.key.pem"
export UDA_SERVER_TLS_CA_CERT="${UDA_ROOT}/etc/.uda/certs/uda-ca.cert.pem"
export UDA_SERVER_TLS_CA_CRL="${UDA_ROOT}/etc/.uda/crl/uda-ca.crl.pem"
```
