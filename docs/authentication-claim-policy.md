---
layout: default
title: Claim policy
parent: Authentication
nav_order: 4
---

# Claim policy
{:.no_toc}

## A claim policy is required

The server refuses to start authenticating unless at least one of `UDA_SERVER_OIDC_AUDIENCE`,
`UDA_SERVER_OIDC_REQUIRED_CLAIMS`, or the legacy client-id policy is configured. Without
one, any valid token from the issuer would be accepted — including tokens issued for a
completely different application.

A `required_claims` value that contains no rules, such as `;` or only whitespace, counts as
not set: it is not a claim policy, and it does not turn off the legacy client-id check.

To accept any valid token deliberately, set `UDA_SERVER_OIDC_POLICY=none` (or
`policy = "none"` for a provider in the config file). The server logs a warning on every
connection when this is in effect. It is not suitable for production.

## Claim policy syntax

`UDA_SERVER_OIDC_REQUIRED_CLAIMS` is a semicolon-separated list of rules, each
`<path>:<op>` or `<path>:<op>:<value>`. `exists` takes no value: a rule such as
`groups:exists:admin` is refused as malformed (use `groups:contains:admin`). Every other op
requires one. A rule may not end in `:`; it is refused rather than having the colon dropped.

| Op | Meaning |
| --- | --- |
| `exists` | the claim is present, with any value |
| `equals` | exact string match |
| `contains` | element of a JSON array claim, or whitespace-delimited token of a string claim (never a substring) |
| `contains_word` | the same test as `contains`, under the name that reads naturally for `scope` |
| `contains_any` | any of a comma-separated list of values (spaces around each value are ignored) |

Claim paths navigate nested claims and index arrays:

```text
preferred_username                     top-level claim
realm_access.roles                     nested object
realm_access.roles[0]                  array element
resource_access.uda-client.roles[1]    deeper nesting
wlcg\.groups                           a claim name containing a literal dot
https://example\.com/roles             a URL-namespaced claim (colons are allowed in the path)
```

Only a claim name beginning `http:`, `https:` or `urn:` may contain colons. For any other
name the op must come straight after it, so a mistyped op is reported rather than read as
part of the name. Spaces around a rule, its path and its op are ignored; the value is used
exactly as written.

Example:

```sh
export UDA_SERVER_OIDC_REQUIRED_CLAIMS="scope:contains_word:uda.read;realm_access.roles:contains:uda-user"
```

The same path syntax is used by the plugin helpers `authPayloadPath()` and
`authPayloadContains()`, so a policy path and a plugin path mean the same thing.
