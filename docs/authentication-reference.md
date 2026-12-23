---
layout: default
title: Configuration reference
parent: Authentication
nav_order: 11
---

# Authentication configuration reference
{:.no_toc}

Every authentication-related environment variable with its default, and where it is explained. The server-side OIDC variables are described in full in [OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}#server-configuration-reference); the keys of the auth config file are in [Multiple identity providers]({{ '/authentication-providers' | relative_url }}).

## TLS

| Variable | Default | Notes |
| --- | --- | --- |
| `UDA_SERVER_TLS_MODE` | `off` | `off`, `server` or `mutual`, case-insensitive; any other value, including an empty one, is an error (710). [TLS setup]({{ '/authentication-tls' | relative_url }}#tls-mode-selection) |
| `UDA_CLIENT_TLS_MODE` | `off` | Same values and the same rule. An `SSL://` host or an SSL-marked host entry means `mutual` when this is unset |
| `UDA_SERVER_SSL_AUTHENTICATE` | unset | Legacy, read only when `UDA_SERVER_TLS_MODE` is not set. `1`, `true`, `yes`, `on` (any case) mean `mutual`; `0`, `false`, `no`, `off` or unset or empty mean off; any other value is an error (710) and the server refuses every connection |
| `UDA_CLIENT_SSL_AUTHENTICATE` | unset | Legacy: `1` means `mutual`. Ignored when `UDA_CLIENT_TLS_MODE` is set |
| `UDA_SERVER_TLS_CERT`, `UDA_SERVER_TLS_KEY` | unset | Required for `server` and `mutual`. Legacy `UDA_SERVER_SSL_CERT`, `UDA_SERVER_SSL_KEY` |
| `UDA_SERVER_TLS_CA_CERT` | unset | Required for `mutual`. Legacy `UDA_SERVER_CA_SSL_CERT` |
| `UDA_SERVER_TLS_CA_CRL` | unset | Optional, `mutual` only. Legacy `UDA_SERVER_CA_SSL_CRL` |
| `UDA_CLIENT_TLS_CA_CERT` | unset | Required for `server` and `mutual`. Legacy `UDA_CLIENT_CA_SSL_CERT` |
| `UDA_CLIENT_TLS_CERT`, `UDA_CLIENT_TLS_KEY` | unset | Required for `mutual`. Legacy `UDA_CLIENT_SSL_CERT`, `UDA_CLIENT_SSL_KEY` |
| `UDA_CLIENT_TLS_VERIFY_HOSTNAME` | `1` | `0` skips hostname verification and logs a warning; the client still refuses to send a token. [Hostname verification]({{ '/authentication-tls' | relative_url }}#hostname-verification) |
| `UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS` | `30` (1 to 3600) | Time limit for the whole handshake, on TLS and plain connections, token check included. Any other value logs a warning and means 30. [Configure the server]({{ '/server_installation/configuration#uda_server_handshake_timeout_seconds' | relative_url }}) |

## Tokens

| Variable | Default | Notes |
| --- | --- | --- |
| `UDA_AUTH_TOKEN` | unset | Client. The access token to send. Empty counts as unset. [OIDC client setup]({{ '/authentication-oidc-client' | relative_url }}) |
| `UDA_ALLOW_TOKEN_WITHOUT_TLS` | off | Client and server. Allow a bearer token on a connection without TLS. Local development only |
| `UDA_SERVER_AUTHENTICATION` | unset | Server. `OIDC` enables bearer-token authentication |
| `UDA_SERVER_AUTH_CONFIG` | unset | Server. Path to the TOML auth config file |

## OIDC provider (server, one provider)

| Variable | Default |
| --- | --- |
| `UDA_SERVER_OIDC_ISSUER` (legacy `UDA_SERVER_KEYCLOAK_REALM`) | unset |
| `UDA_SERVER_OIDC_CLIENT_ID` (legacy `UDA_SERVER_KEYCLOAK_CLIENT_ID`) | unset |
| `UDA_SERVER_OIDC_AUDIENCE` | unset |
| `UDA_SERVER_OIDC_REQUIRED_CLAIMS` | unset |
| `UDA_SERVER_OIDC_POLICY` | `required` (the alternative is `none`) |
| `UDA_SERVER_OIDC_JWKS_URI` | unset (discovery is used) |
| `UDA_SERVER_OIDC_CA_BUNDLE` | unset (system trust store) |
| `UDA_SERVER_OIDC_ALLOWED_ALGS` | `RS256` (an empty list is also `RS256`) |
| `UDA_SERVER_OIDC_VERIFY_ISSUER` | `1` |
| `UDA_SERVER_OIDC_VERIFY_AUDIENCE` | `1` when an audience is set, otherwise `0` |
| `UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS` | `60` (0 to 3600) |
| `UDA_SERVER_OIDC_ALLOW_NO_EXP` | `0` |
| `UDA_SERVER_OIDC_JWKS_CACHE_TTL` | `300` seconds. Read as a leading integer: digits at the start are used and anything after them is ignored, so `10s` is 10; a value that reads as 0 or less, or does not start with a number, is 300 |
| `UDA_SERVER_OIDC_ALLOW_HTTP` | `0` |

## Logging and plugin diagnostics

| Variable | Default | Notes |
| --- | --- | --- |
| `UDA_LOG_MODE` | append | `w` truncates log files when opened. [Logs and audit]({{ '/authentication-logs' | relative_url }}) |
| `UDA_TESTPLUGIN_AUTHZ_URL` | unset | Base URL of the policy decision point; `TESTPLUGIN::authorise()` refuses without it |
| `UDA_TESTPLUGIN_AUTHZ_PATH` | `/access/v1` | |
| `UDA_TESTPLUGIN_AUTHZ_CLAIM` | `email` | The claim sent as `subject.id` |

The Landlock variables (`UDA_LANDLOCK`, `UDA_LANDLOCK_*_PATHS`, `UDA_DOWNLOADABLE_PATHS`) are in [Configuring Landlock]({{ '/server_sandboxing_configuring' | relative_url }}).

## Settings a deployment normally sets

The full table is in [OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}#server-configuration-reference). The ones a deployment normally sets:

| Variable | Notes |
| --- | --- |
| `UDA_SERVER_AUTHENTICATION` | `OIDC` |
| `UDA_SERVER_OIDC_ISSUER` | must equal the token's `iss` exactly |
| `UDA_SERVER_OIDC_AUDIENCE` | required unless you set `REQUIRED_CLAIMS` |
| `UDA_SERVER_OIDC_REQUIRED_CLAIMS` | the authorisation rule |
| `UDA_SERVER_OIDC_JWKS_URI` | recommended: skips the discovery request, halving the IdP requests each connection makes (see [Requests to the IdP]({{ '/authentication-idp-access' | relative_url }}#requests-to-the-idp)). Also needed when the issuer is reachable under a different URL than the one in `iss` |
| `UDA_SERVER_OIDC_CA_BUNDLE` | PEM file of the CA that signs a private IdP's certificate (`ca_bundle` per provider in the config file, which wins). It must be readable by the server (and listed in `UDA_LANDLOCK_READONLY_PATHS` under Landlock). The other caveats (replaces the system store, absolute path, not writable by untrusted users, Landlock grant, 701 and 702/703) are in [Identity provider over HTTPS]({{ '/authentication-idp-access' | relative_url }}#identity-provider-over-https) and the [server table]({{ '/authentication-oidc-server' | relative_url }}#server-configuration-reference) |
| `UDA_SERVER_OIDC_JWKS_CACHE_TTL` | Has no effect under inetd/systemd socket activation, where each connection is a new process (see [Requests to the IdP]({{ '/authentication-idp-access' | relative_url }}#requests-to-the-idp)) |
| `UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS` | leeway applied to `exp` and `nbf`, 0 to 3600 seconds |
| `UDA_SERVER_OIDC_ALLOW_NO_EXP` | Tokens without an `exp` claim are refused (error 704) because they never expire; set `1` only for an issuer that cannot add one |
| `UDA_SERVER_OIDC_ALLOWED_ALGS` | add `ES256` for issuers that use EC keys |

Never set in production: `UDA_SERVER_OIDC_POLICY=none`, `UDA_SERVER_OIDC_ALLOW_HTTP=1`,
`UDA_ALLOW_TOKEN_WITHOUT_TLS=1`. Each disables a protection deliberately, and each logs a
warning every time it takes effect. Without the last one, a server with
`UDA_SERVER_TLS_MODE=off` refuses every bearer token.

To trust more than one identity provider, describe them in a TOML file and set
`UDA_SERVER_AUTH_CONFIG` instead of the `UDA_SERVER_OIDC_*` provider variables above; see
[Multiple identity providers]({{ '/authentication-providers' | relative_url }}).

Where these go depends on how the server is started. Under inetd or systemd socket
activation the usual place is `$UDA_ROOT/etc/udaserver.cfg`, or a file in
`$UDA_ROOT/etc/plugins.d/*.cfg` — every `.cfg` there is sourced after the main config,
which makes it a convenient place for site settings that survive a reinstall.
