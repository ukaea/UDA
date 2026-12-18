---
layout: default
title: Rolling out
parent: Deployment
grand_parent: Authentication
nav_order: 1
---

# Rolling out authentication
{:.no_toc}

The authentication block arrived with UDA protocol 11. The compatibility behaviour is:

| Client | Server | Result |
| --- | --- | --- |
| 10 | 10 | unchanged |
| 11 | 10 | works if the TLS modes are compatible (mutual is the only TLS mode a 2.9.3 server has); a 2.10 client sends `UDA_AUTH_TOKEN` in the handshake of every connection, and the older server ignores it. See [Older servers]({{ '/authentication-oidc-client' | relative_url }}#older-servers) |
| 10 | 11, auth off | works |
| 11 | 11, auth off | works |
| 11 | 11, auth on | works with a token; 700 without |
| 10 | 11, auth on | refused with 700 (recorded as `CLIENT_PROTOCOL_TOO_OLD`) and a message telling the user to upgrade the client |

The practical consequence: **upgrade servers before you require authentication, and
upgrade clients before you turn it on.** A protocol-10 client cannot carry a token at all,
so turning on authentication while old clients remain locks them out with no workaround
other than upgrading.

A safe order:

1. Deploy protocol-11 servers with authentication **off**. Nothing changes for anyone.
2. Roll out protocol-11 clients. Still nothing changes.
3. Enable authentication on one canary server with a permissive policy (audience only).
4. Watch `refused_requests.log`. A run of `CLIENT_PROTOCOL_TOO_OLD` means clients are
   lagging; a run of `OIDC_TOKEN_MISSING` means users have not got tokens yet.
5. Tighten the claim policy.
6. Roll out to the rest.
