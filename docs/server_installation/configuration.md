---
layout: default
title: Configure the server
parent: Server Installation
nav_order: 6
---

# Configure the server
{:.no_toc}

## Contents
{:.no_toc}
1. TOC
{:toc}

The server is configured through environment variables. `udaserver.sh` sets them, for every connection, by
reading three kinds of file before it starts `uda_server`, so a change applies to the next connection. In a source
build the files are in `<etc>`, the `etc` directory of the install prefix; the packages use `/etc/uda`.

| What | File | Read for |
|---|---|---|
| General options | `udaserver.cfg` | log level and directory, plugin registry, library paths, downloadable paths, Landlock policy |
| This site or machine | `machine.d/<domain>.cfg` | settings for one domain, such as loading environment modules on a cluster |
| One plugin | `plugins.d/*.cfg` | file paths, permitted locations and memory limits for that plugin |

## Machine-specific configuration

There is a directory in `<etc>` called `machine.d` in which general configuration options for a specific domain can be set. The server looks for `<etc>/machine.d/<name>.cfg`, where `<name>` is the `UDAHOSTNAME` environment variable if it is set, and otherwise derived from the host's DNS domain name. The exact rule: the output of `dnsdomainname`; if that is empty, the part after the first dot of each name `dnsdomainname -a` prints; if that is empty too, or `dnsdomainname` is not installed, `hostname -f`. This can be used to e.g. load environment modules on an HPC system or shared cluster. 

## General options

Most general server options are set in `<etc>/udaserver.cfg` including the debug level, the file locations of plugin-registration files, and to add the library locations of uda and any uda-plugin builds (as well as any other dependencies such as imas) to the LD_LIBRARY_PATH. 

Set `UDA_LOG_LEVEL` to `ERROR` (the shipped default) for a production deployment. `DEBUG` imposes a severe performance penalty but prints very verbose logs for each incoming request, which helps during server development. The other levels are `INFO`, `WARN` and `ACCESS`.

### UDA_PLUGIN_FAIL_ON_LOAD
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

### UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS
How long a client has to complete the handshake, in seconds: 30 by default. The time runs from the start of the
connection's server process until the server has sent its first reply, and covers the TLS negotiation, the client's first
message and the check of a bearer token, including the requests to the identity provider. It is a limit on the whole
handshake, on TLS and plain connections alike: a peer that keeps sending, but slowly, does not extend it.

When the time is up the server logs an error, records the connection in
[`refused_requests.log`]({{ '/authentication-logs' | relative_url }}) (if it was built with TLS or OIDC) with the
`reason_code` `HANDSHAKE_TIMEOUT`, and closes the connection without a reply. After the handshake it has no effect: the
timeout the client asks for limits how long a session may be idle.

A server that is stuck in something it cannot interrupt at that moment, such as a name lookup while DNS is down, is ended
2 seconds later. It writes `UDA server: ended: handshake not completed within N s, and still busy` to standard error
(`server.log`) and exits with status 142, and there is no record in `refused_requests.log`.

- A whole number from 1 to 3600 sets the limit.
- Unset or empty leaves it at 30.
- Any other value, including `0`, leaves it at 30 and logs a warning. The limit cannot be turned off.

**Example**
```sh
export UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS=60
```

### UDA_DOWNLOADABLE_PATHS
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

The path a client sends may start with, or contain, `$NAME`, which the server replaces with the value of the
environment variable `NAME` in the server's own environment (for example `$MAST_DATA/30420/my_data.nc`, with
`MAST_DATA` set in the server configuration). A client library that has the variable in its own environment
substitutes it before it sends the request, so the server sees the client's value then. The name runs to the next `/`, and a name that is not set is left
as written. The list is checked against the expanded path, and a refusal quotes the path as the client sent it. A
path that does not fit in 1023 characters once expanded is refused.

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

### Finding clients that use an unsupported protocol
Support for clients that use protocol version 6 or older (built from sources older than UDA 0.2.0, 2017, such as IDAM) has
not worked since UDA 2.5.0, and its remaining code will be removed in UDA 3.0. Rebuild such a client with a current UDA
release. The server logs one warning, containing `UNSUPPORTED CLIENT PROTOCOL`, for each session it opens for such a
client, with the client's address and the user name it sent. The shipped `UDA_LOG_LEVEL=ERROR` hides warnings: set it to
`WARN` while you look for clients that still try to connect. A server that requires bearer tokens refuses these clients
instead, and records them as `CLIENT_PROTOCOL_TOO_OLD` in
[`refused_requests.log`]({{ '/authentication-logs' | relative_url }}).

### UDA_PROVENANCE_PLUGIN and UDA_PROVENANCE_EXEC_METHOD
These settings have no effect: the server never calls the provenance function that reads them, so no provenance is
recorded and there is no warning. Remove them from your configuration.

## Linux filesystem restrictions with Landlock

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

## Plugin-specific options

Configuration options for specific plugins are stored in a separate file for each plugin in the `<etc>/plugins.d` directory. This may be to set file paths for additional configuration files required by a plugin at runtime, to set a list of permissible filesystem locations a plugin is permitted to access (e.g. in the  bytes plugin), or to set memory limits on the size of data a plugin is allowed to cache. 

Refer to any plugin-specific documentation for more information on configuration options for a particular plugin.

## Accepting authenticated connections only
UDA supports two kinds of authenticated connection: mutual TLS, where each client presents an X.509 certificate, and OIDC bearer tokens, usually over server-only TLS. See [Authentication]({{ '/authentication' | relative_url }}) for both, and [Deploying UDA with TLS and OIDC authentication]({{ '/authentication-deployment' | relative_url }}) for a staged rollout. For mutual TLS:

```sh
export UDA_SERVER_TLS_MODE=mutual
export UDA_SERVER_TLS_CERT="${UDA_ROOT}/etc/.uda/certs/<server_address>.pem"
export UDA_SERVER_TLS_KEY="${UDA_ROOT}/etc/.uda/keys/<server_address>.key.pem"
export UDA_SERVER_TLS_CA_CERT="${UDA_ROOT}/etc/.uda/certs/uda-ca.cert.pem"
export UDA_SERVER_TLS_CA_CRL="${UDA_ROOT}/etc/.uda/crl/uda-ca.crl.pem"
```
