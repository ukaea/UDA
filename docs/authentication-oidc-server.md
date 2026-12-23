---
layout: default
title: OIDC server setup
parent: Authentication
nav_order: 2
---

# OIDC bearer tokens: server setup
{:.no_toc}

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

Client side: [OIDC client setup]({{ '/authentication-oidc-client' | relative_url }}).

## Building

| CMake option | Effect |
| --- | --- |
| `ENABLE_TLS` | TLS transport only. Needs OpenSSL 1.1.1 or later |
| `ENABLE_OIDC_AUTH` | OIDC bearer-token authentication. Always enables `ENABLE_TLS` as well. Also needs libcurl, jwt-cpp and toml++ (jwt-cpp and toml++ are downloaded if not installed) |
| `SSLAUTHENTICATION` | legacy name for `ENABLE_OIDC_AUTH` |

**Upgrading:** `-DSSLAUTHENTICATION=ON` used to build TLS alone. It now builds OIDC too, and
so needs libcurl, jwt-cpp and toml++. A build that wants TLS without OIDC should use
`-DENABLE_TLS=ON` instead.

## Enabling it

Build with `-DENABLE_OIDC_AUTH=ON`, then on the server:

```sh
export UDA_SERVER_AUTHENTICATION=OIDC
export UDA_SERVER_OIDC_ISSUER="https://<idp-host>/realms/<realm>"
export UDA_SERVER_OIDC_AUDIENCE="uda"
```

The client side is in [OIDC client setup]({{ '/authentication-oidc-client' | relative_url }}). A claim policy is required, see [Claim policy]({{ '/authentication-claim-policy' | relative_url }}).

## Server configuration reference

The identity provider is described either by the `UDA_SERVER_OIDC_*` variables below,
which describe exactly one provider, or by an auth config file that can list several (see
[Multiple identity providers]({{ '/authentication-providers' | relative_url }})).
Setting the file together with any per-provider variable is a configuration error, so it
is never ambiguous which policy is in force.

Defaults are in the [Configuration reference]({{ '/authentication-reference' | relative_url }}).

| Variable | Meaning |
| --- | --- |
| `UDA_SERVER_AUTHENTICATION` | `OIDC` enables bearer-token authentication |
| `UDA_SERVER_AUTH_CONFIG` | Path to a TOML auth config file. Replaces the per-provider variables |
| `UDA_SERVER_OIDC_ISSUER` | Issuer URL. Discovery is fetched from `<issuer>/.well-known/openid-configuration` |
| `UDA_SERVER_OIDC_JWKS_URI` | Explicit JWKS endpoint. Set this to skip discovery entirely, which saves one request to the IdP on every connection (recommended) |
| `UDA_SERVER_OIDC_AUDIENCE` | Required `aud` value. Setting it enables audience verification |
| `UDA_SERVER_OIDC_CLIENT_ID` | Client id, used by the legacy `azp` policy |
| `UDA_SERVER_OIDC_REQUIRED_CLAIMS` | Claim policy rules — see [Claim policy]({{ '/authentication-claim-policy' | relative_url }}) |
| `UDA_SERVER_OIDC_ALLOWED_ALGS` | Comma-separated. `RS256/384/512` and `ES256/384/512` are supported |
| `UDA_SERVER_OIDC_VERIFY_ISSUER` | Verify the `iss` claim |
| `UDA_SERVER_OIDC_VERIFY_AUDIENCE` | Verify the `aud` claim |
| `UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS` | Leeway applied to `exp` and `nbf`. An integer from 0 to 3600; anything else is a configuration error |
| `UDA_SERVER_OIDC_ALLOW_NO_EXP` | Accept validly signed tokens that carry no `exp` claim. Such a token never expires, so its session lasts as long as the connection. Refused (error 704) by default |
| `UDA_SERVER_OIDC_JWKS_CACHE_TTL` | Lifetime of the in-process JWKS cache, seconds. Applies with the config file too. Under inetd each connection is a new process, so the cache is never reused and every connection fetches the keys; see [Requests to the IdP]({{ '/authentication-idp-access' | relative_url }}#requests-to-the-idp) |
| `UDA_SERVER_OIDC_POLICY` | `none` accepts any valid token from the issuer — see [A claim policy is required]({{ '/authentication-claim-policy' | relative_url }}#a-claim-policy-is-required). `required` (the default) or `none`; anything else is a configuration error |
| `UDA_SERVER_OIDC_CA_BUNDLE` | PEM file of the CA(s) that sign the IdP's HTTPS certificate, for a private CA. It **replaces** the system trust store for that provider's discovery and key fetches (redirects included): public CAs are not trusted for it. Unset: the system store, as before. With the config file it is the default for a provider with no `ca_bundle` of its own. The file must exist and be readable or the server refuses every bearer token with 701; the path appears only in the server log. Use an absolute path, and keep the file and its directories unwritable by untrusted users (whoever can change it chooses whom the server trusts). Empty is the same as unset. "Replaces" holds for libcurl's OpenSSL, GnuTLS, wolfSSL, mbedTLS and rustls backends; the old NSS backend (curl before 8.3) also trusts its NSS database. Under Landlock add the file to `UDA_LANDLOCK_READONLY_PATHS`: a missing entry is not caught at load but fails each fetch (702/703) |
| `UDA_SERVER_OIDC_ALLOW_HTTP` | Permit non-HTTPS discovery/JWKS URLs. Testing only. Applies with the config file too |
| `UDA_ALLOW_TOKEN_WITHOUT_TLS` | Allow bearer tokens on connections without TLS. Local development only — see [Tokens and TLS]({{ '/authentication-oidc-client' | relative_url }}#tokens-and-tls) |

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
