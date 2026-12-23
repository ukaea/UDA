---
layout: default
title: Aborted sessions
parent: Server Installation
nav_order: 7
---

# Aborted sessions
{:.no_toc}

A client can abort its session while a request is in progress (see
[cancelling requests]({{ '/client_usage#cancelling-requests' | relative_url }})). The server process
then exits straight away, wherever it is, including inside a plugin, with exit status
`128 + SIGURG` (151 on Linux, 144 on macOS), and sends SIGTERM to the child processes
started by plugins. Buffered log output of that request may be lost.

## Monitoring and connection limits

- systemd: the installed `uda@.service` has `SuccessExitStatus=0 151`, so aborted
  instances are not reported as failed. Edit it if you want them visible to monitoring
  (macOS servers exit with 144).
- The server writes `UDA server: session aborted by client` to standard error before it exits.
- xinetd: with `log_on_success += EXIT`, aborted sessions are logged as
  `EXIT: uda status=151`.
- Every aborted request reconnects, which counts towards the connection limits for
  the client's host (xinetd `cps` and `per_source`, systemd `MaxConnectionsPerSource`).
- Connection limits: repeated cancel-and-retry multiplies servers, up to xinetd `per_source`
  and `cps` (a shared service is deactivated for 10 s when `cps` is exceeded) and systemd
  `MaxConnectionsPerSource`.
- Through SSH tunnels and TCP proxies (nginx, HAProxy) the urgent byte is not forwarded: the
  client returns but each aborted request leaves a server running until its plugin call ends, and
  retries add further servers.
- Sessions aborted before the server has installed its handler (during start-up, the TLS
  handshake or the client handshake) end with the normal start-up error status instead of 151.
  The server installs the handler once the handshake has succeeded, and only for a client that can
  abort a session (protocol version 11, UDA 2.10); for an older client a stray urgent byte is ignored.
- A plugin's own threads are not a way round the server's deferral: if one of them takes the abort
  signal, the server passes it to its own thread, which acts on it only after the request has been
  read or a put has been answered.
- `UDA_SERVER_SESSION_ABORT=0` (default `1`) turns session abort off: the server then ignores the
  urgent byte. A client's cancel still returns at once, but the server carries on with the request
  until the plugin returns or it finds the connection closed. Set it in `udaserver.cfg`
  (`export UDA_SERVER_SESSION_ABORT=0`) or the service's environment. Any other value than a boolean (1/0, true/false, yes/no, on/off) is logged as a
  warning and turns session abort off.
- A server also blocks the abort signal while it receives a request and, for a put, until it has
  sent the reply, so a put is never cut short and is reported as successful.
- Security: the abort is TCP urgent data, not part of the TLS stream. An on-path attacker who can
  inject a TCP segment with URG set can abort a session without breaking TLS (like a forged reset);
  puts are deferred as above. The message `UDA server: session aborted by client` goes to the
  server's original standard error.
- This needs the server to be started per connection, with the client socket on
  standard input, as xinetd, systemd and launchd do. If it cannot be set up, the
  server logs a warning beginning `Session abort disabled` and runs as before.
- An empty `UDA_SERVER_SESSION_ABORT` counts as unset, so session abort stays on. The boolean
  values are accepted in any case.
