---
layout: default
title: Troubleshooting
parent: Deployment
grand_parent: Authentication
nav_order: 4
---

# When it does not work
{:.no_toc}

Read `refused_requests.log` first: it has the reason, and for TLS failures it is the only
place that does — those happen before UDA's protocol exists, so the client cannot be told.

| `reason_code` | Meaning | Usual cause |
| --- | --- | --- |
| `OIDC_TOKEN_BAD_ISSUER` | `iss` mismatch | trailing slash, or a different host name than the one in the token |
| `OIDC_TOKEN_BAD_AUDIENCE` | `aud` mismatch | no audience mapper on the IdP client |
| `OIDC_CLAIM_POLICY_FAILED` | valid token, wrong claims | user not in the group, or the mapper is absent so the claim never arrives |
| `OIDC_TOKEN_EXPIRED` | expired | clock skew between server and IdP, if it is persistent |
| `OIDC_CONFIG_INVALID` | server config | no claim policy, or no issuer |
| `OIDC_IDP_UNREACHABLE` | IdP down or unreachable | IdP outage, firewall or proxy between server and IdP, DNS; every client is refused while it lasts |
| `OIDC_DISCOVERY_FAILED` | discovery | issuer URL wrong (HTTP 4xx), or something other than the IdP answering |
| `OIDC_JWKS_FETCH_FAILED` | signing keys | JWKS URL wrong (HTTP 4xx), or a proxy answering in the IdP's place |
| `OIDC_TOKEN_MISSING` | no token sent | `UDA_AUTH_TOKEN` unset, or a protocol-10 client |
| `CLIENT_PROTOCOL_TOO_OLD` | client too old | upgrade the client library |
| `TLS_CLIENT_CERT_*` | client certificate | the record names the subject and expiry |

To check a token without involving UDA at all, decode it:

```sh
cut -d. -f2 <<< "$UDA_AUTH_TOKEN" | base64 -d 2>/dev/null | jq .
```

Compare `iss`, `aud`, `exp` and your policy claim against the server's configuration. Most
problems are visible from that one command.

## Verifying a deployment

The end-to-end suite can be pointed at a running server:

```sh
UDA_EXTERNAL_SERVER=1 UDA_HOST=uda.example.org UDA_PORT=56565 \
  UDA_E2E_LOGDIR=/var/log/uda \
  test/e2e/keycloak/run_matrix.sh
```

It checks acceptance, refusal with the right codes, the audit records, and protocol
compatibility. The multi-provider checks need a server the suite starts itself
(`UDA_INSTALL`), so they are skipped in this mode. It needs the test realm for its tokens, so it suits a staging server rather
than production.
