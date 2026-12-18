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

Server-only TLS is the recommended mode when using bearer-token (OIDC) authentication because it protects the token in transit without requiring every client to have an X.509 client certificate. Mutual TLS remains available for deployments that use certificate-based client identity.

## Which setup do I need?

| I want to | TLS mode | How the client is identified | Read |
| --- | --- | --- | --- |
| Try UDA on a trusted local network, or test | `off` | not identified. Bearer tokens must not be sent over plain TCP | [Plain TCP]({{ '/authentication-tls' | relative_url }}#plain-tcp) |
| Encrypt the connection and identify users by an OIDC access token (recommended) | `server` | bearer token in `UDA_AUTH_TOKEN` | the five steps below |
| Identify users by an X.509 client certificate | `mutual` | client certificate | [Mutual TLS]({{ '/authentication-tls' | relative_url }}#mutual-tls) |

## TLS and tokens in five steps

1. **Build** with `-DENABLE_OIDC_AUTH=ON`. It turns on TLS as well, and the client needs TLS support too ([OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}#building)).
2. **Server TLS:** give the server a certificate and key whose name matches the host name clients connect to, and set `UDA_SERVER_TLS_MODE=server`.
3. **Server OIDC:** set `UDA_SERVER_AUTHENTICATION=OIDC`, the issuer, and at least one claim policy (an audience or `UDA_SERVER_OIDC_REQUIRED_CLAIMS`); the server refuses to authenticate without one.
4. **Client:** set `UDA_CLIENT_TLS_MODE=server`, `UDA_CLIENT_TLS_CA_CERT` and `UDA_AUTH_TOKEN`.
5. **Check:** `HELP::servermetadata()` shows whether the server was built with TLS and OIDC; a request with a token succeeds and one without is refused with 700. Then prove the policy refuses someone it should: [Deployment]({{ '/authentication-deployment' | relative_url }}).

<a id="recommended-combined-setup"></a>Steps 2 to 4 together (the recommended combined setup):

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

## Pages in this section

| Question | Page |
| --- | --- |
| How do I set up TLS, server-only or mutual? | [TLS setup]({{ '/authentication-tls' | relative_url }}) |
| How do I turn on token authentication on the server? | [OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}) |
| How does a client supply a token? | [OIDC client setup]({{ '/authentication-oidc-client' | relative_url }}) |
| How do I say which tokens are accepted? | [Claim policy]({{ '/authentication-claim-policy' | relative_url }}) |
| Can one server trust several identity providers? | [Multiple identity providers]({{ '/authentication-providers' | relative_url }}) |
| How long does a session last? | [Session lifetime]({{ '/authentication-session' | relative_url }}) |
| What does error 70x or 71x mean? | [Error codes]({{ '/authentication-errors' | relative_url }}) |
| Where do refusals get logged? | [Logs and audit]({{ '/authentication-logs' | relative_url }}) |
| How does a plugin read the verified claims? | [Claims in plugins]({{ '/authentication-plugins' | relative_url }}) |
| Which variable sets what, and what is its default? | [Configuration reference]({{ '/authentication-reference' | relative_url }}) |
| How do I roll this out on a real server, and fix it when it breaks? | [Deployment]({{ '/authentication-deployment' | relative_url }}) |

## Current limitations

Token acquisition and refresh are not implemented in UDA. Clients obtain an access
token externally and provide it via `UDA_AUTH_TOKEN`.

Claim names containing a literal dot must be escaped as `wlcg\.groups` in claim paths.

Authorisation based on scopes, roles or claims is the responsibility of server and plugin
code. UDA verifies the token and exposes the claims.

## Where each old section went

This page used to hold everything. Each former section is now on the page named here.

| Former section | Now at |
| --- | --- |
| <a id="tls-mode-selection"></a>TLS mode selection | [TLS setup]({{ '/authentication-tls' | relative_url }}#tls-mode-selection) |
| <a id="certificate-environment-variables"></a>Certificate environment variables | [TLS setup]({{ '/authentication-tls' | relative_url }}#certificate-environment-variables) |
| <a id="plain-tcp"></a>Plain TCP | [TLS setup]({{ '/authentication-tls' | relative_url }}#plain-tcp) |
| <a id="server-only-tls"></a>Server-only TLS | [TLS setup]({{ '/authentication-tls' | relative_url }}#server-only-tls) |
| <a id="mutual-tls"></a>Mutual TLS | [TLS setup]({{ '/authentication-tls' | relative_url }}#mutual-tls) |
| <a id="oidc--jwt-authentication"></a>OIDC / JWT authentication | [OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}) |
| <a id="calls-to-the-identity-provider"></a>Calls to the identity provider | [Reaching the identity provider]({{ '/authentication-idp-access' | relative_url }}#calls-to-the-identity-provider) |
| <a id="building"></a>Building | [OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}#building) |
| <a id="enabling-it"></a>Enabling it | [OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}#enabling-it) |
| <a id="server-configuration-reference"></a>Server configuration reference | [OIDC server setup]({{ '/authentication-oidc-server' | relative_url }}#server-configuration-reference) |
| <a id="a-claim-policy-is-required"></a>A claim policy is required | [Claim policy]({{ '/authentication-claim-policy' | relative_url }}#a-claim-policy-is-required) |
| <a id="trusting-more-than-one-identity-provider"></a>Trusting more than one identity provider | [Multiple identity providers]({{ '/authentication-providers' | relative_url }}#trusting-more-than-one-identity-provider) |
| <a id="claim-policy-syntax"></a>Claim policy syntax | [Claim policy]({{ '/authentication-claim-policy' | relative_url }}#claim-policy-syntax) |
| <a id="error-codes"></a>Error codes | [Error codes]({{ '/authentication-errors' | relative_url }}#error-codes) |
| <a id="log-files"></a>Log files | [Logs and audit]({{ '/authentication-logs' | relative_url }}#log-files) |
| <a id="who-a-session-belongs-to"></a>Who a session belongs to | [Logs and audit]({{ '/authentication-logs' | relative_url }}#who-a-session-belongs-to) |
| <a id="audit-log-refused_requestslog"></a>Audit log: refused_requests.log | [Logs and audit]({{ '/authentication-logs' | relative_url }}#audit-log-refused_requestslog) |
| <a id="verified-claims-in-plugins"></a>Verified claims in plugins | [Claims in plugins]({{ '/authentication-plugins' | relative_url }}#verified-claims-in-plugins) |
| <a id="diagnostics"></a>Diagnostics | [Claims in plugins]({{ '/authentication-plugins' | relative_url }}#diagnostics) |
| <a id="session-lifetime"></a>Session lifetime | [Session lifetime]({{ '/authentication-session' | relative_url }}#session-lifetime) |
| <a id="older-servers"></a>Older servers | [OIDC client setup]({{ '/authentication-oidc-client' | relative_url }}#older-servers) |
| <a id="changing-token-mid-session-is-not-supported"></a>Changing token mid-session is not supported | [Session lifetime]({{ '/authentication-session' | relative_url }}#changing-token-mid-session-is-not-supported) |
| <a id="client-caches"></a>Client caches | [OIDC client setup]({{ '/authentication-oidc-client' | relative_url }}#client-caches) |
| <a id="client-compatibility"></a>Client compatibility | [OIDC client setup]({{ '/authentication-oidc-client' | relative_url }}#client-compatibility) |
