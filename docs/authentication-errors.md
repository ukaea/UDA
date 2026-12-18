---
layout: default
title: Error codes
parent: Authentication
nav_order: 7
---

# Error codes
{:.no_toc}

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

See [Troubleshooting]({{ '/authentication-troubleshooting' | relative_url }}) for causes and the audit-log reason codes in [Logs]({{ '/authentication-logs' | relative_url }}).
