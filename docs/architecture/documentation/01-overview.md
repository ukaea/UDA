# UDA architecture

Universal Data Access (UDA) lets scientific applications retrieve heterogeneous data
through a uniform native API. Plugins supply the site- or format-specific behavior.
The model describes the UDA 2.10 release: `develop` at `ece4e325`, plus the 2.10
branches that are verified but not yet merged. Elements and steps that depend on
unmerged work say **pending** (or **pending, under repair**, or **later** for work that follows the pending set) and name the branch. These markers will be rewritten against the release commit.

| 2.10 status | Contents |
| --- | --- |
| In `develop` | TLS modes and OIDC bearer-token authentication; protocol 11; plugin interface version 2 (verified claims and host logging), plugin diagnostics and the legacy plugin API shim; installed plugin SDK (`uda_plugin()`, `UDA::plugins`); session cancellation (#148); SIGPIPE guard and poll-based socket waits; MATLAB toolbox over pyuda; Cap'n Proto legacy fallback fix; memory and alignment fixes |
| Pending, under repair (uda-8xg.17) | Lossless dimension compression and dimension-model validation before send (`bugfix/compress-dims-2.10`). The branch is being fixed before it can merge. |
| Pending (verified, awaiting CI) | `TCP_NODELAY` on the server's inherited socket (`bugfix/server-nodelay-2.10`); lazy plugin loading (`feature/lazy-plugin-loading-2.10`); plugin ABI stamp (`feature/plugin-abi-stamp-2.10`); Debian `dpkg-shlibdeps` packaging fix (`bugfix/deb-shlibdeps-2.10`, no architectural change) |
| Later in 2.10 | Batch GET error policies, intended to include per-request dimension failures in collect mode (`feature/get-batch-policy-2.10`) |
| Not in 2.10 | server2 metadata status (deferred); server2 remains experimental and is not modelled |

![](embed:SystemContext)

## Runtime boundaries

A **thin client** translates calls from a language binding, CLI, or native application
into XDR records. A remote UDA server reads those records, dispatches the request to a
plugin, and returns status and data. The server and its loaded plugins share a process.
The forwarding plugin can use the thin-client API from within that process to request
data from a separately deployed UDA endpoint.

An **embedded fat client** calls `fatServer` with native request structures. The
application, library, server-side processing, and loaded plugins share a process.
The plugin's dependencies and data sources must be reachable from that process.

![](embed:Containers)

The code map identifies the production build targets behind the thin and embedded paths.

## Deployment and configuration

The shipped service definitions use systemd, xinetd, or launchd socket activation.
The listener accepts a TCP connection and starts `udaserver.sh` for it. The launcher
sources core settings, any matching machine file, then the installed plugin fragments.
It starts `uda_server` with the accepted socket on standard input. The server process
serves that connection until it closes, times out, the server exits, or the client
aborts the session. An aborted server stops the child processes its plugins started
and exits with status `128 + SIGURG` (151 on Linux), which the shipped `uda@.service`
treats as success.

The supplied launchd template listens on localhost. The systemd template listens on
all IPv4 interfaces. It permits up to 100 connections, with a limit of 30 per source.
The shipped IPv4 xinetd template applies the same total and per-source limits to
server instances. Sites can override these listener settings.

Configuration, binaries, logs, and writable work directories follow the chosen
`UDA_INSTALL_LAYOUT`. `LEGACY` installs use prefix-relative paths. `SYSTEM` installs
use separate locations for configuration, logs, and runtime state. The launcher writes
startup and redirected server output. The server opens its own access, error, and debug
logs according to configuration, and plugins can use configured scratch locations.

![](embed:ThinClientDeployment)

The launcher is specific to the socket-activated form. An embedded application passes
its process environment to the fat client, which can load the configured plugin
catalogue locally. Its file and network access is the access of the application process.

![](embed:FatClientDeployment)

## Transport, identity, and filesystem boundaries

The thin client and `uda_server` use one of three TLS modes: `off` (plain TCP),
`server` (the server presents a certificate that the client verifies), or `mutual`
(both peers present X.509 certificates, the earlier behaviour). TLS is built with
`ENABLE_TLS`; `SSLAUTHENTICATION` is the legacy name for `ENABLE_OIDC_AUTH`. The
server can also use a configured certificate revocation list. TLS protects the same
accepted connection the listener hands to the launcher. The authentication guide
(`authentication.md`) and deployment guide (`authentication-deployment.md`) describe
configuration.

With `ENABLE_OIDC_AUTH`, the caller is identified by an OAuth 2.0 access token that it
obtains from an OpenID Connect provider outside UDA and supplies in `UDA_AUTH_TOKEN`.
From protocol 11 the client sends it in the initial `CLIENT_BLOCK`, and only over TLS
with hostname verification (unless `UDA_ALLOW_TOKEN_WITHOUT_TLS` is set for development). The server verifies the signature against the issuer's
JWKS and checks issuer, audience, lifetime, and the claim policy. It does this locally,
without calling the provider per request. It keeps the verified claims for plugins and
records refusals in an audit log. Clients older than protocol 11 cannot present a token.

![](embed:AuthenticatedRemoteRequest)

In `uda_server`, startup opens logs, applies the configured filesystem policy,
initializes TLS when enabled, creates XDR streams, and initializes the plugin registry.
It then arms session abort on the connection (see the request paths). The client and
server exchange initial XDR state, negotiate the protocol version (11 in 2.10; the lower
of the two peers is used), and, with OIDC enabled, validate the bearer token before
entering the request loop. Pending: with `UDA_PLUGIN_LAZY_LOAD=1`
(`feature/lazy-plugin-loading-2.10`) the registry is filled at startup but each
library is opened at its plugin's first use.
Linux builds with `ENABLE_LANDLOCK` can restrict subsequent filesystem access by that
server process and its loaded plugins. The policy applies after launcher work and log
opening. It is distinct from the downloadable-path policy enforced by the bytes
plugin. This Landlock policy is applied by `uda_server` in the remote deployment.

![](embed:ServerStartup)

A log or policy failure exits during startup, before the request loop. A TLS failure
or a refused token prevents XDR requests on that connection. A request-level routing or plugin error
can be reported through the server status and error stack once the XDR exchange is
established. Access and error logs provide the corresponding server-side context.

![](embed:ServerSecurity)

![](embed:PluginSecurity)

## How access controls apply to a request

1. **Worker startup.** After opening its logs, a Landlock-enabled server installs
   the configured Linux filesystem rules. Those rules constrain subsequent file
   access by the worker and its native plugins. Already-open descriptors remain
   available to the process.
2. **Transport.** When TLS is enabled, the client validates the server certificate,
   and in mutual mode the server validates the client's, before the UDA protocol
   handshake.
3. **Identity.** With OIDC enabled, the server validates the bearer token in the
   initial client block and refuses the session if it is missing or invalid.
   Plugins receive the verified claims through interface version 2.
4. **Plugin selection.** External-user mode restricts metadata lookup and
   standard data dispatch to eligible catalogue entries. A private entry can be
   rejected before its function is called.
5. **File download.** The `bytes` plugin checks whether its service is available
   to the caller and uses the configured downloadable-path policy for file reads.
   The worker's kernel filesystem policy continues to apply when the plugin
   opens files.
