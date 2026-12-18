---
layout: default
title: Session lifetime
parent: Authentication
nav_order: 6
---

# Session lifetime
{:.no_toc}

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

## Changing token mid-session is not supported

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
