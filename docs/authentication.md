---
layout: default
title: Authentication
nav_order: 4
has_children: true
---

# Authenticated and encrypted connections in UDA
{:.no_toc}

UDA supports three transport security modes:

| Mode | Purpose | Client certificate required |
| --- | --- | --- |
| `off` | Plain TCP. No TLS encryption or certificate authentication. | No |
| `server` | Server-only TLS. The server presents a certificate and the client verifies it against a CA bundle. | No |
| `mutual` | Mutual TLS. The server and client both present certificates. This is the legacy X.509 authentication behaviour. | Yes |

TLS 1.2 is the minimum protocol version on both the client and the server; TLS 1.0, TLS
1.1 and the SSL versions cannot be negotiated. When a CRL is configured, the client
certificate is checked against the CRL of the CA that issued it (intermediate CAs are not
checked for revocation). The CRL file must therefore be the issuing CA's; only the first
CRL in the file is read. An expired CRL is reported at startup rather than surfacing as a
blanket client-certificate failure.

Server-only TLS is the recommended mode when using bearer-token (OIDC) authentication because it protects the token in transit without requiring every client to have an X.509 client certificate. Mutual TLS remains available for deployments that use certificate-based client identity.

## Contents
{:.no_toc}
1. TOC
{:toc}

## TLS mode selection

Set the TLS mode independently on the server and client:

```sh
export UDA_SERVER_TLS_MODE=off      # off | server | mutual
export UDA_CLIENT_TLS_MODE=off      # off | server | mutual
```

The legacy SSL environment variables are still supported:

```sh
export UDA_SERVER_SSL_AUTHENTICATE=1
export UDA_CLIENT_SSL_AUTHENTICATE=1
```

Legacy `UDA_*_SSL_AUTHENTICATE=1` maps to `mutual`. The new `UDA_*_TLS_MODE` variables take precedence when both are set.

For client compatibility, a host configured with the `SSL://` prefix or marked as SSL in the client host configuration still enables the legacy mutual TLS behaviour unless `UDA_CLIENT_TLS_MODE` is explicitly set.

## Certificate environment variables

The preferred variable names use `TLS`. Existing `SSL` names remain valid fallbacks.

| Purpose | Preferred variable | Legacy fallback |
| --- | --- | --- |
| Server certificate | `UDA_SERVER_TLS_CERT` | `UDA_SERVER_SSL_CERT` |
| Server private key | `UDA_SERVER_TLS_KEY` | `UDA_SERVER_SSL_KEY` |
| Server CA for client cert verification | `UDA_SERVER_TLS_CA_CERT` | `UDA_SERVER_CA_SSL_CERT` |
| Server CRL for client cert verification | `UDA_SERVER_TLS_CA_CRL` | `UDA_SERVER_CA_SSL_CRL` |
| Client certificate | `UDA_CLIENT_TLS_CERT` | `UDA_CLIENT_SSL_CERT` |
| Client private key | `UDA_CLIENT_TLS_KEY` | `UDA_CLIENT_SSL_KEY` |
| Client CA for server cert verification | `UDA_CLIENT_TLS_CA_CERT` | `UDA_CLIENT_CA_SSL_CERT` |

## Plain TCP

Plain TCP is the default when no TLS mode or legacy SSL authentication variable is set.

```sh
export UDA_SERVER_TLS_MODE=off
export UDA_CLIENT_TLS_MODE=off
```

Use this only on trusted local networks or for testing. Bearer tokens must not be sent over plain TCP.

## Server-only TLS

Server-only TLS encrypts the UDA transport. The server presents a certificate and the client validates it using a CA certificate. The client does not present a certificate.

Server setup:

```sh
export UDA_SERVER_TLS_MODE=server
export UDA_SERVER_TLS_CERT="${UDA_ROOT}/etc/.uda/certs/<server_address>.cert.pem"
export UDA_SERVER_TLS_KEY="${UDA_ROOT}/etc/.uda/keys/<server_address>.key.pem"
```

Client setup:

```sh
export UDA_CLIENT_TLS_MODE=server
export UDA_CLIENT_TLS_CA_CERT="${SSL_HOME}/certs/uda-ca.cert.pem"
```

This is the usual setup for bearer tokens: TLS protects the token in transit, and the client identity comes from the token rather than an X.509 certificate.

## Mutual TLS

Mutual TLS is the existing X.509 authentication mode. It requires a server certificate and key, a client certificate and key, and CA certificates on both sides.

Server setup:

```sh
export UDA_SERVER_TLS_MODE=mutual
export UDA_SERVER_TLS_CERT="${UDA_ROOT}/etc/.uda/certs/<server_address>.cert.pem"
export UDA_SERVER_TLS_KEY="${UDA_ROOT}/etc/.uda/keys/<server_address>.key.pem"
export UDA_SERVER_TLS_CA_CERT="${UDA_ROOT}/etc/.uda/certs/client-ca.cert.pem"
export UDA_SERVER_TLS_CA_CRL="${UDA_ROOT}/etc/.uda/crl/client-ca.crl.pem"
```

Client setup:

```sh
export UDA_CLIENT_TLS_MODE=mutual
export UDA_CLIENT_TLS_CERT="${SSL_HOME}/certs/<username>.cert.pem"
export UDA_CLIENT_TLS_KEY="${SSL_HOME}/keys/<username>.key.pem"
export UDA_CLIENT_TLS_CA_CERT="${SSL_HOME}/certs/server-ca.cert.pem"
```

Equivalent legacy setup:

```sh
export UDA_SERVER_SSL_AUTHENTICATE=1
export UDA_SERVER_SSL_CERT="${UDA_ROOT}/etc/.uda/certs/<server_address>.cert.pem"
export UDA_SERVER_SSL_KEY="${UDA_ROOT}/etc/.uda/keys/<server_address>.key.pem"
export UDA_SERVER_CA_SSL_CERT="${UDA_ROOT}/etc/.uda/certs/client-ca.cert.pem"

export UDA_CLIENT_SSL_AUTHENTICATE=1
export UDA_CLIENT_SSL_CERT="${SSL_HOME}/certs/<username>.cert.pem"
export UDA_CLIENT_SSL_KEY="${SSL_HOME}/keys/<username>.key.pem"
export UDA_CLIENT_CA_SSL_CERT="${SSL_HOME}/certs/server-ca.cert.pem"
```

## OIDC / JWT authentication

OIDC bearer-token authentication is enabled separately from TLS. TLS protects the
connection; the bearer token authenticates the request.

UDA acts as an OAuth 2.0 resource server. It validates JWT access tokens issued by an
OpenID Connect provider (Keycloak, Entra ID and similar), and finds the provider's signing
keys through OIDC discovery. It does not run a login flow, use ID tokens, or obtain tokens
itself. The client supplies an access token it obtained elsewhere.

The server verifies the token signature against the issuer's JWKS, checks the issuer,
audience and lifetime, applies the configured claim policy, and makes the verified claims
available to plugins. It does this locally — it does not call the issuer's introspection
endpoint per request.

### Calls to the identity provider

Discovery and key-set fetches time out after 2 s to connect and 5 s in all (they were 10 s and 30 s), because a
connection that has not authenticated can cause one. A token that is not a well-formed JWT with a supported
asymmetric algorithm is refused before anything is fetched, and the key set is re-fetched for an unknown key id only
when it came from the cache (a set fetched a moment ago cannot be stale). A refused client is told a fixed sentence
ending `[reason=<REASON_CODE>]`; the detail is in `refused_requests.log` on the server.

### Building

| CMake option | Effect |
| --- | --- |
| `ENABLE_TLS` | TLS transport only. Needs OpenSSL 1.1.1 or later |
| `ENABLE_OIDC_AUTH` | OIDC bearer-token authentication. Always enables `ENABLE_TLS` as well. Also needs libcurl, jwt-cpp and toml++ (jwt-cpp and toml++ are downloaded if not installed) |
| `SSLAUTHENTICATION` | legacy name for `ENABLE_OIDC_AUTH` |

**Upgrading:** `-DSSLAUTHENTICATION=ON` used to build TLS alone. It now builds OIDC too, and
so needs libcurl, jwt-cpp and toml++. A build that wants TLS without OIDC should use
`-DENABLE_TLS=ON` instead.

### Enabling it

Build with `-DENABLE_OIDC_AUTH=ON`, then on the server:

```sh
export UDA_SERVER_AUTHENTICATION=OIDC
export UDA_SERVER_OIDC_ISSUER="https://<idp-host>/realms/<realm>"
export UDA_SERVER_OIDC_AUDIENCE="uda"
```

and on the client:

```sh
export UDA_AUTH_TOKEN="<access-token>"
```

UDA does not acquire or refresh tokens. Clients obtain an access token externally and
provide it in `UDA_AUTH_TOKEN`.

### Server configuration reference

The identity provider is described either by the `UDA_SERVER_OIDC_*` variables below,
which describe exactly one provider, or by an auth config file that can list several (see
[Trusting more than one identity provider](#trusting-more-than-one-identity-provider)).
Setting the file together with any per-provider variable is a configuration error, so it
is never ambiguous which policy is in force.

| Variable | Default | Meaning |
| --- | --- | --- |
| `UDA_SERVER_AUTHENTICATION` | unset | `OIDC` enables bearer-token authentication |
| `UDA_SERVER_AUTH_CONFIG` | unset | Path to a TOML auth config file. Replaces the per-provider variables |
| `UDA_SERVER_OIDC_ISSUER` | — | Issuer URL. Discovery is fetched from `<issuer>/.well-known/openid-configuration` |
| `UDA_SERVER_OIDC_JWKS_URI` | — | Explicit JWKS endpoint. Set this to skip discovery entirely, which saves one request to the IdP on every connection (recommended) |
| `UDA_SERVER_OIDC_AUDIENCE` | — | Required `aud` value. Setting it enables audience verification |
| `UDA_SERVER_OIDC_CLIENT_ID` | — | Client id, used by the legacy `azp` policy |
| `UDA_SERVER_OIDC_REQUIRED_CLAIMS` | — | Claim policy rules — see below |
| `UDA_SERVER_OIDC_ALLOWED_ALGS` | `RS256` | Comma-separated. `RS256/384/512` and `ES256/384/512` are supported |
| `UDA_SERVER_OIDC_VERIFY_ISSUER` | `1` | Verify the `iss` claim |
| `UDA_SERVER_OIDC_VERIFY_AUDIENCE` | `1` when an audience is set | Verify the `aud` claim |
| `UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS` | `60` | Leeway applied to `exp` and `nbf`. An integer from 0 to 3600; anything else is a configuration error |
| `UDA_SERVER_OIDC_ALLOW_NO_EXP` | `0` | Accept validly signed tokens that carry no `exp` claim. Such a token never expires, so its session lasts as long as the connection. Refused (error 704) by default |
| `UDA_SERVER_OIDC_JWKS_CACHE_TTL` | `300` | Lifetime of the in-process JWKS cache, seconds. Applies with the config file too. Under inetd each connection is a new process, so the cache is never reused and every connection fetches the keys; see `authentication-deployment.md`, "Requests to the IdP" |
| `UDA_SERVER_OIDC_POLICY` | unset | `none` accepts any valid token from the issuer — see below. `required` (the default) or `none`; anything else is a configuration error |
| `UDA_SERVER_OIDC_CA_BUNDLE` | unset | PEM file of the CA(s) that sign the IdP's HTTPS certificate, for a private CA. It **replaces** the system trust store for that provider's discovery and key fetches (redirects included): public CAs are not trusted for it. Unset: the system store, as before. With the config file it is the default for a provider with no `ca_bundle` of its own. The file must exist and be readable or the server refuses every bearer token with 701; the path appears only in the server log. Use an absolute path, and keep the file and its directories unwritable by untrusted users (whoever can change it chooses whom the server trusts). Empty is the same as unset. "Replaces" holds for libcurl's OpenSSL, GnuTLS, wolfSSL, mbedTLS and rustls backends; the old NSS backend (curl before 8.3) also trusts its NSS database. Under Landlock add the file to `UDA_LANDLOCK_READONLY_PATHS`: a missing entry is not caught at load but fails each fetch (702/703) |
| `UDA_SERVER_OIDC_ALLOW_HTTP` | unset | Permit non-HTTPS discovery/JWKS URLs. Testing only. Applies with the config file too |
| `UDA_ALLOW_TOKEN_WITHOUT_TLS` | unset | Allow bearer tokens on connections without TLS. Local development only — see below |

`exp` and `nbf` are always validated when present; there is no option to disable that.
Clock skew tolerance is configurable, the checks themselves are not. A token with no `exp`
claim is refused with error 704 unless `UDA_SERVER_OIDC_ALLOW_NO_EXP=1` (or `allow_no_exp = true`
for that provider in the config file) is set; tokens from standard providers such as Keycloak
always carry `exp`.

The algorithm is pinned by `UDA_SERVER_OIDC_ALLOWED_ALGS`, not taken from the token's own
`alg` header. A token whose header asks for an algorithm outside the whitelist is
rejected, including an unsigned (`alg: none`) token and one signed with HMAC using the
issuer's public key.

Legacy aliases, still accepted: `UDA_SERVER_KEYCLOAK_REALM` for
`UDA_SERVER_OIDC_ISSUER`, and `UDA_SERVER_KEYCLOAK_CLIENT_ID` for
`UDA_SERVER_OIDC_CLIENT_ID`. When configured this way the server applies the legacy
policy of requiring `azp` to equal the client id. Setting `UDA_SERVER_OIDC_REQUIRED_CLAIMS`
(with at least one rule) replaces that check: the legacy `azp == client_id` test is applied
only when no claim rule is configured, so add an `azp:equals:<client id>` rule if you still want it.

### A claim policy is required

The server refuses to start authenticating unless at least one of `UDA_SERVER_OIDC_AUDIENCE`,
`UDA_SERVER_OIDC_REQUIRED_CLAIMS`, or the legacy client-id policy is configured. Without
one, any valid token from the issuer would be accepted — including tokens issued for a
completely different application.

A `required_claims` value that contains no rules, such as `;` or only whitespace, counts as
not set: it is not a claim policy, and it does not turn off the legacy client-id check.

To accept any valid token deliberately, set `UDA_SERVER_OIDC_POLICY=none` (or
`policy = "none"` for a provider in the config file). The server logs a warning on every
connection when this is in effect. It is not suitable for production.

### Trusting more than one identity provider

A server can accept tokens from several identity providers: a site Keycloak and a
collaborating institution's, say. List them in a TOML file and point
`UDA_SERVER_AUTH_CONFIG` at it:

```toml
# /etc/uda/auth.toml
[[oidc.provider]]
name     = "site"
issuer   = "https://keycloak.example.org/realms/uda"
audience = "uda"
required_claims = ["groups:contains:/uda-users"]

[[oidc.provider]]
name     = "partner"
issuer   = "https://login.partner.example"
audience = "uda"
required_claims = [
    "scope:contains_word:uda.read",
    "azp:equals:uda-portal",
]
clock_skew_seconds = 30
```

```sh
export UDA_SERVER_AUTHENTICATION=OIDC
export UDA_SERVER_AUTH_CONFIG=/etc/uda/auth.toml
```

Each provider takes these keys:

| Key | Default | Meaning |
| --- | --- | --- |
| `issuer` | required | Issuer URL; must equal the tokens' `iss` exactly |
| `name` | the issuer | Label used in the server log |
| `audience` | — | Required `aud` value. Setting it enables audience verification |
| `required_claims` | — | Claim policy: an array with one rule per element, or one semicolon-separated string |
| `jwks_uri` | — | Explicit JWKS endpoint; skips discovery |
| `ca_bundle` | — | PEM file of the CA(s) trusted for this provider's HTTPS fetches; replaces the system store. Overrides `UDA_SERVER_OIDC_CA_BUNDLE`; `ca_bundle = ""` is the same as absent, so the variable then applies. Same rules: absolute path, not writable by untrusted users |
| `allowed_algs` | `["RS256"]` | Accepted signing algorithms |
| `verify_issuer` | `true` | May be `false` only when there is a single provider |
| `verify_audience` | `true` when an audience is set | Verify the `aud` claim |
| `clock_skew_seconds` | `60` | Leeway applied to `exp` and `nbf`, 0–3600 |
| `allow_no_exp` | `false` | Accept tokens with no `exp` claim. They never expire, so the session lasts as long as the connection |
| `policy` | `"required"` | `"none"` accepts any valid token from this issuer. Testing only |

How a token is matched to a provider:

- With **one** provider, nothing changes: the token is verified against it, exactly as
  with the environment variables.
- With **several**, the token's `iss` is read before verification and must exactly equal
  one provider's `issuer` (a trailing slash is a different issuer). The token is then
  verified against that provider alone: its keys, audience, lifetime and claim policy. An
  unverified `iss` only chooses among issuers you have configured; a token claiming one
  issuer but signed by another's key is refused. Discovery and keys are only ever fetched
  from configured URLs, never from a URL the token supplies.
- A token whose issuer is not configured is refused with 707 (`TOKEN_BAD_ISSUER`), with
  one provider or several, before any discovery document or key set is fetched for it.

The file is checked strictly. An unknown key (a misspelt `required_claims`, say), a value
of the wrong type, a malformed claim rule, a provider with no claim policy, or two
providers with the same issuer is a configuration error naming the file and line, and the
server refuses every token until it is fixed. The file is read for each connection, so a
change takes effect on the next one.

On a Linux server built with Landlock, the file is read after the sandbox is in place, so
it must be readable under the sandbox policy. The shipped policy grants UDA's
configuration directory (`/etc/uda` with the `SYSTEM` layout, the install's `etc`
otherwise), so a file kept there needs nothing more. Kept anywhere else, add it to
`UDA_LANDLOCK_READONLY_PATHS`, or the server refuses every token with 701 and logs that
the file cannot be read. The same applies to the TLS certificate, key, CA and CRL files.
See [server sandboxing]({{ '/server_sandboxing' | relative_url }}).

Subject identifiers are only unique within an issuer. A plugin that identifies users on a
server with more than one provider should key on `iss` and `sub` together, not `sub`
alone.

### Claim policy syntax

`UDA_SERVER_OIDC_REQUIRED_CLAIMS` is a semicolon-separated list of rules, each
`<path>:<op>` or `<path>:<op>:<value>`. `exists` takes no value: a rule such as
`groups:exists:admin` is refused as malformed (use `groups:contains:admin`). Every other op
requires one. A rule may not end in `:`; it is refused rather than having the colon dropped.

| Op | Meaning |
| --- | --- |
| `exists` | the claim is present, with any value |
| `equals` | exact string match |
| `contains` | element of a JSON array claim, or whitespace-delimited token of a string claim (never a substring) |
| `contains_word` | the same test as `contains`, under the name that reads naturally for `scope` |
| `contains_any` | any of a comma-separated list of values (spaces around each value are ignored) |

Claim paths navigate nested claims and index arrays:

```text
preferred_username                     top-level claim
realm_access.roles                     nested object
realm_access.roles[0]                  array element
resource_access.uda-client.roles[1]    deeper nesting
wlcg\.groups                           a claim name containing a literal dot
https://example\.com/roles             a URL-namespaced claim (colons are allowed in the path)
```

Only a claim name beginning `http:`, `https:` or `urn:` may contain colons. For any other
name the op must come straight after it, so a mistyped op is reported rather than read as
part of the name. Spaces around a rule, its path and its op are ignored; the value is used
exactly as written.

Example:

```sh
export UDA_SERVER_OIDC_REQUIRED_CLAIMS="scope:contains_word:uda.read;realm_access.roles:contains:uda-user"
```

The same path syntax is used by the plugin helpers `authPayloadPath()` and
`authPayloadContains()`, so a policy path and a plugin path mean the same thing.

### Recommended combined setup

```sh
# Server
export UDA_SERVER_TLS_MODE=server
export UDA_SERVER_TLS_CERT="${UDA_ROOT}/etc/.uda/certs/<server_address>.cert.pem"
export UDA_SERVER_TLS_KEY="${UDA_ROOT}/etc/.uda/keys/<server_address>.key.pem"
export UDA_SERVER_AUTHENTICATION=OIDC
export UDA_SERVER_OIDC_ISSUER="https://<idp-host>/realms/<realm>"
export UDA_SERVER_OIDC_AUDIENCE="uda"
export UDA_SERVER_OIDC_REQUIRED_CLAIMS="scope:contains_word:uda.read"

# Client
export UDA_CLIENT_TLS_MODE=server
export UDA_CLIENT_TLS_CA_CERT="${SSL_HOME}/certs/uda-ca.cert.pem"
export UDA_AUTH_TOKEN="<access-token>"
```

A bearer token sent over a `TLS_MODE=off` connection is readable, and replayable, by
anything on the network path, so UDA refuses it:

- the client does not send it, and fails with 710 (`UDA_TLS_ERR_CONFIG_INVALID`);
- the server refuses one that arrives anyway (from an older client, say) with 710, and
  records `OIDC_TOKEN_WITHOUT_TLS` in `refused_requests.log`.

For local development against a plain-TCP server, set `UDA_ALLOW_TOKEN_WITHOUT_TLS=1` on
both sides. Each then logs a warning on every connection. Never set it in production.

## Error codes

Authentication and TLS failures return stable numeric codes. An OIDC failure occurs after
the client block has been received, so it reaches the client in the server block. A TLS
failure happens before the UDA protocol is established and therefore cannot: the client
sees a local TLS error, and the server's specific reason is recorded server-side in
`refused_requests.log`.

The macro is `UDA_AUTH_ERR_<name>` (700–709) or `UDA_TLS_ERR_<name>` (710–712). For the
700-range codes, the server's audit log records the same name with an `OIDC_` prefix
(`UDA_AUTH_ERR_TOKEN_EXPIRED` is `OIDC_TOKEN_EXPIRED`). The one exception is 700 for a
pre-protocol-11 client, which is recorded as `CLIENT_PROTOCOL_TOO_OLD`.

| Code | Name | Meaning and action |
| --- | --- | --- |
| 700 | `TOKEN_MISSING` | No token supplied. Set `UDA_AUTH_TOKEN`, or upgrade a pre-protocol-11 client |
| 701 | `CONFIG_INVALID` | Server OIDC configuration is wrong or has no claim policy, the discovery document names a different issuer, an `http` discovery URL or `jwks_uri` was refused (unless `UDA_SERVER_OIDC_ALLOW_HTTP` is set), or `UDA_SERVER_AUTHENTICATION` is set on a server built without OIDC support |
| 702 | `DISCOVERY_FAILED` | The issuer answered, but its discovery document could not be used (HTTP 4xx, not JSON, no `jwks_uri`), or the issuer's TLS certificate is not trusted (system CA store, or the provider's `ca_bundle`; see [Identity provider over HTTPS]({{ '/authentication-deployment' | relative_url }}#identity-provider-over-https)) |
| 703 | `JWKS_FETCH_FAILED` | The issuer answered, but its signing keys could not be used (HTTP 4xx, not a key set, unusable key material), or the JWKS host's TLS certificate is not trusted |
| 704 | `TOKEN_INVALID` | Signature invalid, malformed token, unknown key id, no usable `exp` claim (unless `allow_no_exp` is set), or an `exp`, `nbf` or `iat` more than 9e9 seconds from the epoch (year 2255) |
| 705 | `CLAIM_POLICY_FAILED` | The token is valid but does not satisfy the claim policy |
| 706 | `TOKEN_EXPIRED` | `exp` is in the past (or `nbf` in the future). Obtain a fresh token |
| 707 | `TOKEN_BAD_ISSUER` | `iss` does not match the configured issuer, or names no configured provider |
| 708 | `TOKEN_BAD_AUDIENCE` | `aud` does not contain the configured audience |
| 709 | `IDP_UNREACHABLE` | The identity provider could not be reached, timed out, or answered with a server error (5xx). Not a client or configuration fault: every client is refused until the IdP is back |
| 710 | `CONFIG_INVALID` | TLS configuration error — certificate, key, or CRL; a bearer token on a connection without TLS; or TLS requested of a client or server built without TLS support |
| 711 | `HANDSHAKE_FAILED` | TLS handshake failed, including client certificate rejection |
| 712 | `HOSTNAME_MISMATCH` | The server certificate does not match the connected hostname |

## Log files

The server forks per connection, and its log files are opened in **append** mode so that
records from successive connections accumulate. They therefore grow without bound and a
deployment should rotate them. `UDA_LOG_MODE=w` restores the previous truncate-on-open
behaviour, in which each new connection discarded the previous connection's logs.

## Who a session belongs to

When a token is accepted, `auth.log` gets one line at the INFO level:

```text
Auth: session authenticated provider=<name> iss=<issuer> sub=<sub> expires_in=<N>s|none
```

`sub` is the verified claim in plain text (`-` when the token has none), the one place the server records
the verified identity. The access log is unchanged: it holds the client-asserted user name.

## Audit log: `refused_requests.log`

Every connection refused before it completes normally is recorded as one JSON object per
line in `<logdir>/refused_requests.log`. This is the record of refusals that `access.log`
(completed requests) and `auth.log` (diagnostics) do not cover, and it is the only place
the precise reason for a server-side TLS rejection appears.

A connection that closes without sending anything is not a refusal and is not recorded:
a load balancer's TCP health check, for example, or a client that declined to send its
token over cleartext (710). The server notes it in `auth.log` at debug level only.

The file is opened in append mode and is not affected by `UDA_LOG`. Each record is
written in a single append, so server processes handling concurrent connections cannot
interleave.

Fields that do not apply to a given stage are omitted rather than emitted empty.

| Field | Always | Meaning |
| --- | --- | --- |
| `ts` | yes | ISO 8601 UTC, milliseconds |
| `event` | yes | always `refused_request` |
| `stage` | yes | `tls_config`, `tls_handshake`, `client_block`, `oidc_auth`, `protocol` |
| `outcome` | yes | always `refused` |
| `reason_code` | yes | see below |
| `server_pid` | yes | the per-connection server process |
| `uda_error_code` | | the numeric code from the table above |
| `message` | | the operator's detail. The client is told a fixed, generic sentence ending ` [reason=<reason_code>]`, never this text: it can name configuration paths, policy and the issuer |
| `peer_ip`, `peer_port` | | the refused client |
| `client_username`, `client_version` | | from the client block, when decoded |
| `tls_mode`, `tls_version`, `tls_cipher` | | TLS stages |
| `client_cert_subject`, `client_cert_issuer`, `client_cert_serial` | | TLS stages |
| `client_cert_not_before`, `client_cert_not_after` | | TLS stages |
| `client_cert_fingerprint_sha256` | | TLS stages |
| `client_cert_verify_result` | | X509_V_* code; omitted when not applicable |
| `token_error` | | `missing`, `expired`, `bad_issuer`, `bad_audience`, `claim_policy`, `config`, `idp_unreachable`, `invalid` |
| `oidc_issuer` | | the issuer the server was configured with |
| `oidc_sub` | | the token's `sub`, in plain text, only when its signature was verified (a claim policy failure). Absent for a token that did not verify: its `sub` is whatever the sender chose |
| `decode_error` | | client block / protocol detail |

`reason_code` vocabulary, stable across releases:

```text
TLS_SERVER_CERT_CONFIG_ERROR   TLS_CRL_LOAD_FAILED
TLS_CLIENT_CERT_EXPIRED        TLS_CLIENT_CERT_NOT_YET_VALID
TLS_CLIENT_CERT_UNTRUSTED      TLS_CLIENT_CERT_REVOKED
TLS_CLIENT_CERT_MISSING        TLS_HANDSHAKE_FAILED
OIDC_TOKEN_MISSING             OIDC_TOKEN_EXPIRED
OIDC_TOKEN_INVALID             OIDC_TOKEN_BAD_ISSUER
OIDC_TOKEN_BAD_AUDIENCE        OIDC_CLAIM_POLICY_FAILED
OIDC_CONFIG_INVALID            OIDC_DISCOVERY_FAILED
OIDC_JWKS_FETCH_FAILED         OIDC_IDP_UNREACHABLE
OIDC_TOKEN_WITHOUT_TLS         CLIENT_PROTOCOL_TOO_OLD
CLIENT_BLOCK_MALFORMED
```

Example — an expired client certificate rejected during a mutual-TLS handshake:

```json
{"ts":"2026-09-17T10:31:02.417Z","event":"refused_request","stage":"tls_handshake","outcome":"refused","reason_code":"TLS_CLIENT_CERT_EXPIRED","uda_error_code":711,"message":"TLS handshake failed (SSL_ERROR_SSL)","peer_ip":"192.0.2.10","peer_port":41234,"server_pid":21877,"tls_mode":"mutual","client_cert_verify_result":10,"client_cert_subject":"/CN=alice","client_cert_not_after":"2026-08-01T00:00:00Z"}
```

## Verified claims in plugins

The verified token payload is available to plugins through the plugin interface:

| Function | Use |
| --- | --- |
| `authPayloadValue(key, pi)` | exact top-level claim name |
| `authPayloadPath(path, pi)` | claim path with nesting and array indexing |
| `authPayloadContains(path, value, pi)` | membership in an array claim or a space-delimited claim |
| `authPayloadJSONString(pi)` | every claim, as a JSON object |

The claims are the token payload exactly as the issuer signed it. `authPayloadJSONString`
returns it with every claim keeping its JSON type (`exp` a number, `email_verified` a
boolean, `realm_access` an object), so it can be parsed and forwarded as-is. The other
functions return text: a string claim as-is, anything else as its JSON serialisation
(`realm_access.roles` → `["uda-user","offline_access"]`).

Returned pointers stay valid for the life of the request's claims, so a plugin can hold
several results at once (the subject while it reads the roles, say). On plugin invocation
paths that carry no authenticated token, the payload is null and every function returns
nothing rather than reading uninitialised memory.

The payload is carried in an `auth_payload` field added at the end of
`IDAM_PLUGIN_INTERFACE`, which is interface version 2 (`UDA_PLUGIN_INTERFACE_VERSION`).
The interface version is negotiated per plugin, like the client/server protocol version:
the server calls each plugin with the lower of version 2 and the interface version the
plugin is registered with, the sixth column of its `udaPlugins.conf` entry:

```
HELP, function, helpPlugin, libhelp_plugin.so, *, 2, 1, 1, Service Discovery, HELP::services()
```

A plugin registered as version 1 (the default, and what existing configuration files say)
is called with version 1 exactly as before, and the claim helpers return nothing for it. To
give a plugin the claims, rebuild it against these headers with
`THISPLUGIN_MAX_INTERFACE_VERSION` 2 and register it as version 2. In-tree plugins built
with the `uda_plugin()` CMake function take this from its `INTERFACE_VERSION` argument; the
HELP, BYTES, UDA and template plugins are registered as version 2.

A plugin registered for a newer interface than the server implements is refused with an
error instead of being called. A plugin that calls another (`callPlugin`) gives it at most
the version it was itself given, so a version-1 plugin cannot pass the claims on.

An upgraded installation that keeps its existing `udaPlugins.conf` keeps calling every
plugin with version 1, so `TESTPLUGIN::authorise()` reports no verified token until the TESTPLUGIN
entry is changed to 2.

UDA authenticates the token and exposes its claims. Authorisation — deciding what a given
subject may read — remains the responsibility of server and plugin code.

## Diagnostics

`HELP::servermetadata()` reports what the server was compiled with (`tls_support`,
`oidc_support`, and so on), its version and its plugin interface version. It is the
fastest way to tell "the server ignores my token" from "the server was not built with
authentication support". It deliberately reports nothing about the run-time TLS or token
configuration; the refusal code a client receives and the server log cover that.

`TESTPLUGIN::authorise()` exercises the claim-to-authorisation-service path against an external
policy decision point (PDP), using the OpenID AuthZEN Access Evaluation request and
response. It sends `POST {UDA_TESTPLUGIN_AUTHZ_URL}{UDA_TESTPLUGIN_AUTHZ_PATH}` with the token claim
named by `UDA_TESTPLUGIN_AUTHZ_CLAIM` (default `email`) as `subject.id`, `IDS`/`summary` as the
resource, `can_read` as the action, and the verified claims under `context.claims`. It
reports `authorised` only when the reply is `{"decision": true}`.

`UDA_TESTPLUGIN_AUTHZ_PATH` defaults to `/access/v1`, the path served by the
[IMAS AuthZEN reference server](https://github.com/jholloc/imas_authzen_server). A PDP
that uses the AuthZEN 1.0 specification path needs
`UDA_TESTPLUGIN_AUTHZ_PATH=/access/v1/evaluation`. The request is never redirected, because
its body carries the caller's claims.

It is a test and demonstration function, not an access control mechanism. It is part of TESTPLUGIN, not the
HELP plugin, so that the default plugin set has no HTTP client and no environment variables that call out from
the server. TESTPLUGIN is installed but is not registered unless an administrator adds it to the plugin
configuration (the Keycloak test rig and the OIDC demo do).

## Session lifetime

**An authenticated session lasts for the lifetime of the client–server connection or the
lifetime of the token, whichever is shorter.**

You attach a token obtained elsewhere; the server verifies it once, during the handshake;
and the claims from that single verification are what the connection runs on. When the
token's own expiry passes, the server closes the connection.

That is the whole rule. The detail behind it:

- **The token is verified once, not per request.** Verification happens at the handshake.
  No signature check, no JWKS lookup and no claim evaluation happens on the data path.
- **The server keeps no copy of the token.** It decodes the token at the handshake only when it verifies tokens,
  overwrites and frees it as soon as the gate has answered, and never decodes it otherwise: a server without
  `UDA_SERVER_AUTHENTICATION` drops the payload as it reads it. Plugins see an empty authentication block, never
  the token.
- **The client sends the token once per connection, in the handshake.** Every later request on the connection has
  `CLIENTFLAG_AUTHENTICATE` cleared and carries no token bytes. A new connection (age timeout, cancel, a server that
  died, a switch of endpoint) is a new handshake, which attaches whatever `UDA_AUTH_TOKEN` is then. A fat client has
  no handshake and attaches nothing: OIDC needs the client/server build.
- **A token that arrives later anyway is dropped, not examined.** A server that receives the flag after the
  handshake (an older 2.10 build, or another implementation) reads the bytes into a scratch buffer and discards
  them, silently: nothing is stored, parsed or trusted.
- **Expiry is enforced before each request is served**, using the expiry from the token
  verified at the handshake, and the same clock skew allowance used to verify it. Once it
  passes, the server refuses with error **706** and closes the connection. The client
  receives the error before the socket closes, so it can tell an expired session from a
  network failure.
- **A connection may therefore end at any time**, when its token expires. Clients that
  hold long-lived connections should expect 706 and reconnect with a fresh token.

### Older servers

A 2.10 client with `UDA_AUTH_TOKEN` set sends the token once to a 2.9.3 server: the handshake is sent at protocol 11
before the server's version is known. The 2.9.3 server skips the fields it does not know, so the token is ignored,
and from then on the negotiated version is 10 and no message carries it. The client refuses to send the token over an
unencrypted connection unless `UDA_ALLOW_TOKEN_WITHOUT_TLS=1`.

### Changing token mid-session is not supported

A client cannot change identity on an existing connection. A different token sent on a
connection that is already established is ignored — not honoured, and not rejected.

**To use a new token, open a new connection.** Setting `UDA_AUTH_TOKEN` partway through a session takes effect at
the next connection, since the client reads it only when it sends a handshake. That is the client's responsibility: UDA
has no mechanism for a server to answer a request while also saying "by the way, the token
you just sent was ignored", and inventing one for this case is not worth the protocol
surface.

Caveats worth stating plainly:

- A token refreshed mid-session has no effect until the client reconnects, and nothing
  reports that.
- A token revoked at the identity provider continues to work until it expires or the
  connection closes. Revocation is not observed; only expiry is. Deployments needing
  prompt revocation should issue short-lived tokens, which shortens the session with them.
- Nothing in a response identifies which token authorised it. Recording a token
  fingerprint against each request is a natural extension when provenance work needs it,
  and would be the point at which a server could report the token actually in scope.

## Client caches

A client with `UDA_AUTH_TOKEN` set does not read or write its file or memcached caches, whatever the `fileCache`
and `cache` properties say (the properties still read back as set). A cache is keyed by request, not by identity,
so data one identity was allowed to read would be served to the next process that asks. The client logs
"client cache disabled because UDA_AUTH_TOKEN is set" once, at INFO.

## Client compatibility

The authentication block was introduced with UDA protocol version 11.

| Client | Server | Behaviour |
| --- | --- | --- |
| 10 | 10 | unchanged |
| 10 | 11, authentication off | works |
| 10 | 11, authentication on | refused with 700 and `CLIENT_PROTOCOL_TOO_OLD` |
| 11 | 10 | works; the token is ignored by the older server |

## Current limitations

Token acquisition and refresh are not implemented in UDA. Clients obtain an access
token externally and provide it via `UDA_AUTH_TOKEN`.

Claim names containing a literal dot must be escaped as `wlcg\.groups` in claim paths.

Authorisation based on scopes, roles or claims is the responsibility of server and plugin
code. UDA verifies the token and exposes the claims.
