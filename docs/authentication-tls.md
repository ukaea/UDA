---
layout: default
title: TLS setup
parent: Authentication
nav_order: 1
---

# TLS setup
{:.no_toc}

How to choose a TLS mode and configure certificates. For the overview, see [Authentication]({{ '/authentication' | relative_url }}).

TLS 1.2 is the minimum protocol version on both the client and the server; TLS 1.0, TLS
1.1 and the SSL versions cannot be negotiated. When a CRL is configured, the client
certificate is checked against the CRL of the CA that issued it (intermediate CAs are not
checked for revocation). The CRL file must therefore be the issuing CA's; only the first
CRL in the file is read. An expired CRL is reported at startup rather than surfacing as a
blanket client-certificate failure.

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

## What each mode needs

| Mode | Server | Client |
| --- | --- | --- |
| `off` | nothing | nothing |
| `server` | certificate and key (`UDA_SERVER_TLS_CERT`, `UDA_SERVER_TLS_KEY`) | CA certificate (`UDA_CLIENT_TLS_CA_CERT`) |
| `mutual` | certificate, key and CA certificate (`UDA_SERVER_TLS_CA_CERT`); CRL optional (`UDA_SERVER_TLS_CA_CRL`) | CA certificate, certificate and key (`UDA_CLIENT_TLS_CA_CERT`, `UDA_CLIENT_TLS_CERT`, `UDA_CLIENT_TLS_KEY`) |

A missing or unloadable file is a TLS configuration error (710), for example `No CA certificate path; set UDA_CLIENT_TLS_CA_CERT`. There is no fallback to the system trust store for these CA settings. The legacy `SSL` names listed above are accepted in place of each variable. On the client, the certificate, key and CA given in the host configuration are used only when the matching environment variable is unset or empty.

`UDA_SERVER_TLS_MODE` and `UDA_CLIENT_TLS_MODE` take `off`, `server` or `mutual`, in any letter case. Any other value is a configuration error (710) that names the variable (`Invalid UDA_SERVER_TLS_MODE value 'x'; expected off, server, or mutual`); it is not read as `off`. An empty value is an error too: it does not count as unset.

## Hostname verification

The server certificate must match the name clients connect to — UDA verifies the hostname
against the certificate. Connecting by IP to a certificate issued for a name fails with
error 712, correctly. Connecting by IP address works if the certificate has a matching IP
subject alternative name. If `UDA_AUTH_TOKEN` is set and the client has no server hostname to
verify against, it aborts the TLS connection with error 712 and does not send the token; without
a token the connection proceeds with certificate chain verification only, and a warning is logged.
Likewise, with `UDA_CLIENT_TLS_VERIFY_HOSTNAME=0` the client refuses to send a token (error 712);
the setting is honoured only for connections that carry no token.

## Next

- Add bearer tokens: [OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}) and [OIDC client setup]({{ '/authentication-oidc-client' | relative_url }}).
- A staged rollout on a real server: [Deployment]({{ '/authentication-deployment' | relative_url }}).
- Refusal codes: [Error codes]({{ '/authentication-errors' | relative_url }}).
