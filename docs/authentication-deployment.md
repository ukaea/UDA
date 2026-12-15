---
layout: default
title: Deployment
parent: Authentication
nav_order: 1
---

# Deploying UDA with TLS and OIDC authentication
{:.no_toc}

A runbook for enabling authentication on a real UDA server. It assumes you have an
identity provider already; UDA does not issue tokens.

If you want to see the mechanism working before committing to a design, `demo/oidc/`
brings the whole thing up in containers with a guided walkthrough.

## Contents
{:.no_toc}
1. TOC
{:toc}

## Decide these four things first

Most failed deployments are a wrong answer to one of these, not a bug.

**1. What identifies a UDA user in your IdP?** A group, a realm role, a client role, a
scope? Whatever you pick has to actually appear in the access token, which usually means
attaching a protocol mapper. A claim that is not in the token does not exist as far as UDA
is concerned.

**2. What audience will tokens carry?** UDA checks `aud`. If your IdP does not add one,
add an audience mapper. Accepting any audience means accepting tokens minted for a
different application entirely.

**3. Is the issuer URL identical everywhere?** UDA compares the token's `iss` claim to
`UDA_SERVER_OIDC_ISSUER` as a **string**. `https://idp.example/realms/x` and
`https://idp.example/realms/x/` are different. So are `localhost` and `127.0.0.1`.

**4. Does the UDA server host have network access to the IdP?** The server fetches the
discovery document and signing keys itself. Firewalls between the server and the IdP are a
common and confusing failure, because the client can reach the IdP perfectly well.

## Build

```sh
cmake -B build -DENABLE_OIDC_AUTH=ON -DBUILD_SHARED_LIBS=ON
cmake --build build && cmake --install build
```

`ENABLE_OIDC_AUTH=ON` always enables TLS transport as well, so a bearer token can always be sent encrypted;
`ENABLE_TLS` can also be set on its own. For local development only, a client can send a token over plain TCP
at run time by setting `UDA_ALLOW_TOKEN_WITHOUT_TLS=1`.

Dependencies: nlohmann/json is required and is found with `find_package`; jwt-cpp and
toml++ (which reads the auth config file) are required only for OIDC. Each is downloaded
at a pinned version when the system does not provide it. For packaging or an air-gapped
build, set `-DUDA_FETCH_DEPENDENCIES=OFF` and provide them as system packages
(toml++ is `libtomlplusplus-dev`, `tomlplusplus-devel` or Homebrew `tomlplusplus`), or point
`FETCHCONTENT_SOURCE_DIR_<NAME>` at a local copy.

Verify what a built server actually has:

```
HELP::servermetadata()
```

## Configure, in stages

Do not enable everything at once. Each stage below is independently verifiable, and when
something breaks you want to know which layer it was.

### Stage 1 — TLS only, no tokens

```sh
export UDA_SERVER_TLS_MODE=server
export UDA_SERVER_TLS_CERT=/etc/uda/certs/server.cert.pem
export UDA_SERVER_TLS_KEY=/etc/uda/private/server.key.pem
```

The server reads the key as its service user, which is `uda` for the DEB and RPM packages (and for any
`UDA_INSTALL_LAYOUT=SYSTEM` install that does not set `UDA_SERVICE_USER`). A key that only root can read makes every
TLS connection fail under the packaged service. Make the key readable by that user, and the directory searchable:

```sh
chown root:uda /etc/uda/private /etc/uda/private/server.key.pem
chmod 0750 /etc/uda/private
chmod 0640 /etc/uda/private/server.key.pem
```

Client:

```sh
export UDA_CLIENT_TLS_MODE=server
export UDA_CLIENT_TLS_CA_CERT=/etc/uda/certs/ca.cert.pem
```

The server certificate must match the name clients connect to — UDA verifies the hostname
against the certificate. Connecting by IP to a certificate issued for a name fails with
error 712, correctly. Connecting by IP address works if the certificate has a matching IP
subject alternative name. If `UDA_AUTH_TOKEN` is set and the client has no server hostname to
verify against, it aborts the TLS connection with error 712 and does not send the token; without
a token the connection proceeds with certificate chain verification only, and a warning is logged.
Likewise, with `UDA_CLIENT_TLS_VERIFY_HOSTNAME=0` the client refuses to send a token (error 712);
the setting is honoured only for connections that carry no token.

Use `mutual` instead of `server` if you want certificate-based client identity as well.
That needs `UDA_SERVER_TLS_CA_CERT` on the server and a certificate and key on each client.

Confirm a plain request works before continuing.

### Stage 2 — add OIDC, with a permissive policy

```sh
export UDA_SERVER_AUTHENTICATION=OIDC
export UDA_SERVER_OIDC_ISSUER=https://idp.example.org/realms/fusion
export UDA_SERVER_OIDC_AUDIENCE=uda
```

An audience is a claim policy, so this is already a real gate: it accepts any token minted
for UDA by that issuer. Confirm that a user with a token gets in and that a user without
one is refused with 700.

### Stage 3 — tighten to the rule you actually want

```sh
export UDA_SERVER_OIDC_REQUIRED_CLAIMS='groups:contains:/uda-users'
```

Now confirm the part that matters: **a valid token from someone outside that group is
refused with 705.** If you cannot demonstrate a refusal, you have not demonstrated a
policy.

## Environment reference

See `docs/authentication.md` for the full table. The ones a deployment normally sets:

| Variable | Notes |
| --- | --- |
| `UDA_SERVER_AUTHENTICATION` | `OIDC` |
| `UDA_SERVER_OIDC_ISSUER` | must equal the token's `iss` exactly |
| `UDA_SERVER_OIDC_AUDIENCE` | required unless you set `REQUIRED_CLAIMS` |
| `UDA_SERVER_OIDC_REQUIRED_CLAIMS` | the authorisation rule |
| `UDA_SERVER_OIDC_JWKS_URI` | recommended: skips the discovery request, halving the IdP requests each connection makes (see [Requests to the IdP](#requests-to-the-idp)). Also needed when the issuer is reachable under a different URL than the one in `iss` |
| `UDA_SERVER_OIDC_CA_BUNDLE` | PEM file of the CA that signs a private IdP's certificate (`ca_bundle` per provider in the config file, which wins). Replaces the system trust store for the IdP fetches, so no system-wide CA install is needed and public CAs are not trusted for that provider. Must be readable by the server (and listed in `UDA_LANDLOCK_READONLY_PATHS` under Landlock); a missing file is 701 with the path only in the server log, but a missing Landlock entry fails at fetch time (702/703), not when the configuration loads. Use an absolute path; the file and its directories must not be writable by untrusted users. Empty counts as unset |
| `UDA_SERVER_OIDC_JWKS_CACHE_TTL` | default 300s. Has no effect under inetd/systemd socket activation, where each connection is a new process (see below) |
| `UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS` | default 60 |
| `UDA_SERVER_OIDC_ALLOW_NO_EXP` | default off. Tokens without an `exp` claim are refused (error 704) because they never expire; set `1` only for an issuer that cannot add one |
| `UDA_SERVER_OIDC_ALLOWED_ALGS` | default `RS256`; add `ES256` for issuers that use EC keys |

Never set in production: `UDA_SERVER_OIDC_POLICY=none`, `UDA_SERVER_OIDC_ALLOW_HTTP=1`,
`UDA_ALLOW_TOKEN_WITHOUT_TLS=1`. Each disables a protection deliberately, and each logs a
warning every time it takes effect. Without the last one, a server with
`UDA_SERVER_TLS_MODE=off` refuses every bearer token.

To trust more than one identity provider, describe them in a TOML file and set
`UDA_SERVER_AUTH_CONFIG` instead of the `UDA_SERVER_OIDC_*` provider variables above; see
"Trusting more than one identity provider" in `docs/authentication.md`.

Where these go depends on how the server is started. Under inetd or systemd socket
activation the usual place is `$UDA_ROOT/etc/udaserver.cfg`, or a file in
`$UDA_ROOT/etc/plugins.d/*.cfg` — every `.cfg` there is sourced after the main config,
which makes it a convenient place for site settings that survive a reinstall.

## Rolling it out

The authentication block arrived with UDA protocol 11. The compatibility behaviour is:

| Client | Server | Result |
| --- | --- | --- |
| 10 | 10 | unchanged |
| 11 | 10 | works — the token is not sent, because the block is only serialised when both ends are at 11 |
| 10 | 11, auth off | works |
| 11 | 11, auth off | works |
| 11 | 11, auth on | works with a token; 700 without |
| 10 | 11, auth on | refused with 700 and a message telling the user to upgrade the client |

The practical consequence: **upgrade servers before you require authentication, and
upgrade clients before you turn it on.** A protocol-10 client cannot carry a token at all,
so turning on authentication while old clients remain locks them out with no workaround
other than upgrading.

A safe order:

1. Deploy protocol-11 servers with authentication **off**. Nothing changes for anyone.
2. Roll out protocol-11 clients. Still nothing changes.
3. Enable authentication on one canary server with a permissive policy (audience only).
4. Watch `refused_requests.log`. A run of `CLIENT_PROTOCOL_TOO_OLD` means clients are
   lagging; a run of `OIDC_TOKEN_MISSING` means users have not got tokens yet.
5. Tighten the claim policy.
6. Roll out to the rest.

## Operating it

### Logs

| File | Contents |
| --- | --- |
| `refused_requests.log` | one JSON object per refused connection — the audit trail |
| `auth.log` | authentication diagnostics |
| `Access.log` | completed requests |
| `Error.log`, `DebugServer.log` | general server logs |

Log files are opened in **append** mode. The server forks per connection, so they grow
continuously and need rotation — a plain `logrotate` entry with `copytruncate` is enough.
`refused_requests.log` is opened independently of `UDA_LOG`, so turning down the debug log
level does not switch off the audit trail.

Worth alerting on:

- any `TLS_CLIENT_CERT_REVOKED`
- a sustained rate of `OIDC_TOKEN_INVALID` from one peer
- any `OIDC_CONFIG_INVALID`, `OIDC_IDP_UNREACHABLE`, `OIDC_DISCOVERY_FAILED` or `OIDC_JWKS_FETCH_FAILED`, which
  mean the server cannot validate anyone's token and is refusing everyone
- the `UDA_SERVER_OIDC_POLICY=none` warning in the server log of a production server

### Requests to the IdP

The server is started per connection by inetd or systemd socket activation, and each
connection verifies one token in a fresh process. Nothing is cached between connections,
so **every connection fetches from the IdP** before it is served:

- the discovery document (`<issuer>/.well-known/openid-configuration`), unless
  `UDA_SERVER_OIDC_JWKS_URI` (or `jwks_uri` in the config file) is set; then
- the signing keys (JWKS).

Two consequences for a deployment:

- **Set the JWKS URI.** It removes the discovery request, so each connection makes one
  request to the IdP instead of two. For Keycloak it is
  `<issuer>/protocol/openid-connect/certs`; the `jwks_uri` field of the discovery document
  gives it for any IdP.
- **The IdP is on every connection's critical path.** Its latency is added to each
  connection, and while it is unreachable every client is refused with 709
  (`IDP_UNREACHABLE`, audit reason `OIDC_IDP_UNREACHABLE`). Monitor it as a dependency of
  the UDA service, and keep the network path between them short.

`UDA_SERVER_OIDC_JWKS_CACHE_TTL` governs the in-process key cache. Under inetd that cache
lives for one connection and is never reused, so the setting has no practical effect there.

### Identity provider over HTTPS

The discovery document and the JWKS are fetched with libcurl over HTTPS, and the IdP's
certificate is checked against a trust store. An untrusted certificate fails the fetch: 702
(`DISCOVERY_FAILED`) when it is the discovery document, 703 (`JWKS_FETCH_FAILED`) when it is
the JWKS, which is the case when `UDA_SERVER_OIDC_JWKS_URI` is set, or when the discovery
document points at a different host.

**IdP with a private CA: set a CA bundle.** This is the recommended route. Point
`UDA_SERVER_OIDC_CA_BUNDLE` at a PEM file holding the CA certificate(s) that sign the IdP's
certificate, or set `ca_bundle` on a provider in the auth config file. A provider's
`ca_bundle` wins; the environment variable is the default for a provider with none, and an
empty value counts as unset. The bundle **replaces** the system store for that provider's
discovery and JWKS fetches, redirects included, so public CAs are not trusted for it. The
exception is libcurl built with the old NSS backend (curl before 8.3), where the bundle adds
to the NSS database instead of replacing it. Use an absolute path, and make sure the file
and its directories cannot be written by untrusted users: whoever can change the bundle
decides which IdP the server trusts. A bundle that is missing or unreadable makes the
server refuse every bearer token with 701 (`CONFIG_INVALID`); the path appears only in the server log. Nothing needs
installing in the system trust store.

**No bundle set: the system CA store.** Behaviour is as before: UDA sets no CA file or
directory, and libcurl uses the default compiled into the host's build. Environment variables
such as `CURL_CA_BUNDLE` and `SSL_CERT_FILE` should not be relied on (the first is read only
by the `curl` tool, the second depends on the libcurl build). An IdP whose certificate is
issued by a private CA can alternatively be trusted by installing that CA in the system
trust store, but that trusts it for everything on the host; prefer the bundle.

On a server built with `ENABLE_LANDLOCK=ON`, the trust store, or the CA bundle, must also be
readable under the sandbox policy. The starter policy grants the common system trust stores:
`/etc/ssl`, `/etc/pki`, `/usr/share/ca-certificates`, `/usr/local/share/ca-certificates`,
`/etc/ca-certificates` and `/var/lib/ca-certificates`. A CA bundle kept outside the configuration directory and the trust stores above, and a
trust store kept anywhere else or reached through a symlink that points elsewhere (Landlock
checks the resolved path), must be added to `UDA_LANDLOCK_READONLY_PATHS`. The server does
not detect a missing entry when it loads the configuration: every fetch fails instead, with 702 or 703, like
an untrusted certificate; the Landlock error appears only in the server log.

Every URL must be `https`, including the `jwks_uri` the discovery document publishes. An
`http` URL is refused with 701 (`CONFIG_INVALID`) unless `UDA_SERVER_OIDC_ALLOW_HTTP=1` is
set, which is for testing only. A redirect to an `http` URL is not followed and fails the
fetch like a certificate problem (702 or 703). An IdP behind a TLS
reverse proxy must therefore know its public `https` address. For Keycloak, set
`KC_HOSTNAME=https://<public host>` and `KC_PROXY_HEADERS=xforwarded`. Then check the URLs
in `<issuer>/.well-known/openid-configuration`:

```sh
curl -s https://idp.example.org/realms/fusion/.well-known/openid-configuration | grep -o '"jwks_uri":"[^"]*"'
```

### The server cache

With `UDA_SERVER_AUTHENTICATION` set, the server uses no cache: it neither reads nor writes memcached, and logs that once at the start of each connection. A cache entry is keyed on the request and the client's settings, not on who asked, so an entry made for one caller could otherwise be served to a caller the claim policy would refuse. If you build the server with memcached support, memcached must be private to the server host or network and trusted: anything that can write to it can put data in front of every client of a server that has no authentication.

The cost is that an authenticated deployment gets no cache hits: every request reaches the plugin. The `NO_MEMCACHE` build option is described in [server_installation.md](server_installation.md).

### Key rotation

Because the keys are fetched for each connection, a rotation at the IdP is picked up by the
next connection. A token signed with a key id the fetched key set does not contain triggers
one immediate refetch, which covers a rotation that lands between the two. Only a rotation
faster than that can fail, and it fails closed.

### Token lifetime bounds the session

A session lasts for the connection or the token, whichever is shorter. The token is
verified once at the handshake; when its expiry passes, the server refuses the next
request with 706 and closes the connection.

So **token lifetime is a deployment parameter**, not just an IdP detail:

- Short tokens mean sessions end more often. Clients that hold long connections must
  handle 706 by reconnecting with a fresh token.
- Long tokens mean a revoked credential keeps working longer, because UDA observes expiry
  but not revocation.
- Five to fifteen minutes suits most deployments. Go shorter only if clients reconnect
  cleanly, and confirm that before requiring it in production.

A client cannot swap tokens on an open connection — a replacement is ignored. Clients
refreshing tokens must reconnect.

## When it does not work

Read `refused_requests.log` first: it has the reason, and for TLS failures it is the only
place that does — those happen before UDA's protocol exists, so the client cannot be told.

| `reason_code` | Meaning | Usual cause |
| --- | --- | --- |
| `OIDC_TOKEN_BAD_ISSUER` | `iss` mismatch | trailing slash, or a different host name than the one in the token |
| `OIDC_TOKEN_BAD_AUDIENCE` | `aud` mismatch | no audience mapper on the IdP client |
| `OIDC_CLAIM_POLICY_FAILED` | valid token, wrong claims | user not in the group, or the mapper is absent so the claim never arrives |
| `OIDC_TOKEN_EXPIRED` | expired | clock skew between server and IdP, if it is persistent |
| `OIDC_CONFIG_INVALID` | server config | no claim policy, or no issuer |
| `OIDC_IDP_UNREACHABLE` | IdP down or unreachable | IdP outage, firewall or proxy between server and IdP, DNS; every client is refused while it lasts |
| `OIDC_DISCOVERY_FAILED` | discovery | issuer URL wrong (HTTP 4xx), or something other than the IdP answering |
| `OIDC_JWKS_FETCH_FAILED` | signing keys | JWKS URL wrong (HTTP 4xx), or a proxy answering in the IdP's place |
| `OIDC_TOKEN_MISSING` | no token sent | `UDA_AUTH_TOKEN` unset, or a protocol-10 client |
| `CLIENT_PROTOCOL_TOO_OLD` | client too old | upgrade the client library |
| `TLS_CLIENT_CERT_*` | client certificate | the record names the subject and expiry |

To check a token without involving UDA at all, decode it:

```sh
cut -d. -f2 <<< "$UDA_AUTH_TOKEN" | base64 -d 2>/dev/null | jq .
```

Compare `iss`, `aud`, `exp` and your policy claim against the server's configuration. Most
problems are visible from that one command.

## Verifying a deployment

The end-to-end suite can be pointed at a running server:

```sh
UDA_EXTERNAL_SERVER=1 UDA_HOST=uda.example.org UDA_PORT=56565 \
  UDA_E2E_LOGDIR=/var/log/uda \
  test/e2e/keycloak/run_matrix.sh
```

It checks acceptance, refusal with the right codes, the audit records, and protocol
compatibility. The multi-provider checks need a server the suite starts itself
(`UDA_INSTALL`), so they are skipped in this mode. It needs the test realm for its tokens, so it suits a staging server rather
than production.
