---
layout: default
title: Operating
parent: Deployment
grand_parent: Authentication
nav_order: 3
---

# Operating an authenticated server
{:.no_toc}

## Logs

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

## The server cache

UDA 2.10 is built without memcached support, so the server has no cache, with or without `UDA_SERVER_AUTHENTICATION`: every request reaches the plugin. (A server cache entry is keyed on the request and the client's settings, not on who asked, so the server code also skips the cache whenever authentication is on.)

## Token lifetime bounds the session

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
