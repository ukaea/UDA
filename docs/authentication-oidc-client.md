---
layout: default
title: OIDC client setup
parent: Authentication
nav_order: 3
---

# OIDC bearer tokens: client setup
{:.no_toc}

On the client:

```sh
export UDA_AUTH_TOKEN="<access-token>"
```

UDA does not acquire or refresh tokens. Clients obtain an access token externally and
provide it in `UDA_AUTH_TOKEN`.

An empty `UDA_AUTH_TOKEN` counts as unset. A token longer than 16384 bytes is not sent: the client fails with 704 (`TOKEN_INVALID`) and a message asking for a smaller token (fewer groups or roles in its claims).

## Tokens and TLS

A bearer token sent over a `TLS_MODE=off` connection is readable, and replayable, by
anything on the network path, so UDA refuses it:

- the client does not send it, and fails with 710 (`UDA_TLS_ERR_CONFIG_INVALID`);
- the server refuses one that arrives anyway (from an older client, say) with 710, and
  records `OIDC_TOKEN_WITHOUT_TLS` in `refused_requests.log`.

For local development against a plain-TCP server, set `UDA_ALLOW_TOKEN_WITHOUT_TLS=1` on
both sides. Each then logs a warning on every connection. Never set it in production.

## Older servers

A 2.10 client with `UDA_AUTH_TOKEN` set sends the token in the handshake of every new connection, including a reconnect after an age timeout, a cancel or an endpoint switch, and to any server: a new connection starts at protocol 11 before the server's version is known. Switching back to an already-open connection does no new handshake. The 2.9.3 server skips the fields it does not know, so it receives the token but does not check it, and the token is ignored; from then on the negotiated version is 10 and no later message on that connection carries it. The client refuses to send the token over an
unencrypted connection unless `UDA_ALLOW_TOKEN_WITHOUT_TLS=1`. A 2.9.3 server does mutual TLS only, so the token reaches it only over mutual TLS or with `UDA_ALLOW_TOKEN_WITHOUT_TLS=1`.

The token is a bearer credential: set `UDA_AUTH_TOKEN` only for servers you trust with it, and prefer tokens restricted to the server's audience.

## Client caches

A client with `UDA_AUTH_TOKEN` set does not read or write its file or memcached caches, whatever the `fileCache`
and `cache` properties say (the properties still read back as set). A cache is keyed by request, not by identity,
so data one identity was allowed to read would be served to the next process that asks. The client logs
"client cache disabled because UDA_AUTH_TOKEN is set" once, at INFO.

## Client compatibility

The authentication block was introduced with UDA protocol version 11.

The version table is in [Rolling out]({{ '/authentication-rollout' | relative_url }}).

See also [Session lifetime]({{ '/authentication-session' | relative_url }}) for what happens when the token expires, and [Error codes]({{ '/authentication-errors' | relative_url }}).
