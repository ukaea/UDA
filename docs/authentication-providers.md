---
layout: default
title: Multiple identity providers
parent: Authentication
nav_order: 5
---

# Trusting more than one identity provider
{:.no_toc}

A server can accept tokens from several identity providers: a site Keycloak and a
collaborating institution's, say. List them in a TOML file and point
`UDA_SERVER_AUTH_CONFIG` at it:

```toml
# /etc/uda/auth.toml
[[oidc.provider]]
name     = "site"
issuer   = "https://keycloak.example.org/realms/uda"
audience = "uda"
required_claims = ["groups:contains:/uda-users"]

[[oidc.provider]]
name     = "partner"
issuer   = "https://login.partner.example"
audience = "uda"
required_claims = [
    "scope:contains_word:uda.read",
    "azp:equals:uda-portal",
]
clock_skew_seconds = 30
```

```sh
export UDA_SERVER_AUTHENTICATION=OIDC
export UDA_SERVER_AUTH_CONFIG=/etc/uda/auth.toml
```

Each provider takes these keys:

| Key | Default | Meaning |
| --- | --- | --- |
| `issuer` | required | Issuer URL; must equal the tokens' `iss` exactly |
| `name` | the issuer | Label used in the server log |
| `audience` | — | Required `aud` value. Setting it enables audience verification |
| `required_claims` | — | Claim policy: an array with one rule per element, or one semicolon-separated string |
| `jwks_uri` | — | Explicit JWKS endpoint; skips discovery |
| `ca_bundle` | — | PEM file of the CA(s) trusted for this provider's HTTPS fetches; replaces the system store. Overrides `UDA_SERVER_OIDC_CA_BUNDLE`; `ca_bundle = ""` is the same as absent, so the variable then applies. Same rules: absolute path, not writable by untrusted users |
| `allowed_algs` | `["RS256"]` | Accepted signing algorithms |
| `verify_issuer` | `true` | May be `false` only when there is a single provider |
| `verify_audience` | `true` when an audience is set | Verify the `aud` claim |
| `clock_skew_seconds` | `60` | Leeway applied to `exp` and `nbf`, 0–3600 |
| `allow_no_exp` | `false` | Accept tokens with no `exp` claim. They never expire, so the session lasts as long as the connection |
| `policy` | `"required"` | `"none"` accepts any valid token from this issuer. Testing only |

How a token is matched to a provider:

- With **one** provider, nothing changes: the token is verified against it, exactly as
  with the environment variables.
- With **several**, the token's `iss` is read before verification and must exactly equal
  one provider's `issuer` (a trailing slash is a different issuer). The token is then
  verified against that provider alone: its keys, audience, lifetime and claim policy. An
  unverified `iss` only chooses among issuers you have configured; a token claiming one
  issuer but signed by another's key is refused. Discovery and keys are only ever fetched
  from configured URLs, never from a URL the token supplies.
- A token whose issuer is not configured is refused with 707 (`TOKEN_BAD_ISSUER`), with
  one provider or several, before any discovery document or key set is fetched for it.

The file is checked strictly. An unknown key (a misspelt `required_claims`, say), a value
of the wrong type, a malformed claim rule, a provider with no claim policy, or two
providers with the same issuer is a configuration error naming the file and line, and the
server refuses every token until it is fixed. The file is read for each connection, so a
change takes effect on the next one.

On a Linux server built with Landlock, the file is read after the sandbox is in place, so
it must be readable under the sandbox policy. The shipped policy grants UDA's
configuration directory (`/etc/uda` with the `SYSTEM` layout, the install's `etc`
otherwise), so a file kept there needs nothing more. Kept anywhere else, add it to
`UDA_LANDLOCK_READONLY_PATHS`, or the server refuses every token with 701 and logs that
the file cannot be read. The same applies to the TLS certificate, key, CA and CRL files.
See [server sandboxing]({{ '/server_sandboxing' | relative_url }}).

Subject identifiers are only unique within an issuer. A plugin that identifies users on a
server with more than one provider should key on `iss` and `sub` together, not `sub`
alone.
