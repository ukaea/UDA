---
layout: default
title: Logs and audit
parent: Authentication
nav_order: 8
---

# Logs and the refusal audit log
{:.no_toc}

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
| `stage` | yes | `tls_config`, `tls_handshake`, `client_block`, `oidc_auth`, `protocol`, `server_block` |
| `outcome` | yes | always `refused` |
| `reason_code` | yes | see the vocabulary below |
| `server_pid` | yes | the per-connection server process |
| `uda_error_code` | | the numeric code from the [error code table]({{ '/authentication-errors' | relative_url }}) |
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
CLIENT_BLOCK_MALFORMED         HANDSHAKE_TIMEOUT
```

`HANDSHAKE_TIMEOUT` means that the client had not completed the handshake within
[`UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS`]({{ '/server_installation/configuration#uda_server_handshake_timeout_seconds' | relative_url }}).
It can occur in the stages `tls_handshake`, `client_block`, `oidc_auth` and `server_block`, and the stage says what the
server was waiting for. A peer that sends nothing at all, but keeps its connection open, is recorded in this way too.
There is no record if the server was stuck in a name lookup when the time ran out and had to be ended: look for
`handshake not completed` in the server's standard error (`server.log`).

Example — an expired client certificate rejected during a mutual-TLS handshake:

```json
{"ts":"2026-09-17T10:31:02.417Z","event":"refused_request","stage":"tls_handshake","outcome":"refused","reason_code":"TLS_CLIENT_CERT_EXPIRED","uda_error_code":711,"message":"TLS handshake failed (SSL_ERROR_SSL)","peer_ip":"192.0.2.10","peer_port":41234,"server_pid":21877,"tls_mode":"mutual","client_cert_verify_result":10,"client_cert_subject":"/CN=alice","client_cert_not_after":"2026-08-01T00:00:00Z"}
```
