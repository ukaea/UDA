---
layout: default
title: Deployment
parent: Authentication
has_children: true
nav_order: 10
---

# Deploying UDA with TLS and OIDC authentication
{:.no_toc}

A runbook for enabling authentication on a real UDA server. It assumes you have an
identity provider already; UDA does not issue tokens.

If you want to see the mechanism working before committing to a design, `demo/oidc/`
brings the whole thing up in containers with a guided walkthrough.

## Contents
{:.no_toc}
1. TOC
{:toc}

## Decide these four things first

Most failed deployments are a wrong answer to one of these, not a bug.

**1. What identifies a UDA user in your IdP?** A group, a realm role, a client role, a
scope? Whatever you pick has to actually appear in the access token, which usually means
attaching a protocol mapper. A claim that is not in the token does not exist as far as UDA
is concerned.

**2. What audience will tokens carry?** UDA checks `aud`. If your IdP does not add one,
add an audience mapper. Accepting any audience means accepting tokens minted for a
different application entirely.

**3. Is the issuer URL identical everywhere?** UDA compares the token's `iss` claim to
`UDA_SERVER_OIDC_ISSUER` as a **string**. `https://idp.example/realms/x` and
`https://idp.example/realms/x/` are different. So are `localhost` and `127.0.0.1`.

**4. Does the UDA server host have network access to the IdP?** The server fetches the
discovery document and signing keys itself. Firewalls between the server and the IdP are a
common and confusing failure, because the client can reach the IdP perfectly well.

## Build

```sh
cmake -B build -DENABLE_OIDC_AUTH=ON -DBUILD_SHARED_LIBS=ON
cmake --build build && cmake --install build
```

`ENABLE_OIDC_AUTH=ON` always enables TLS transport as well, so a bearer token can always be sent encrypted;
`ENABLE_TLS` can also be set on its own. For local development only, a client can send a token over plain TCP
at run time by setting `UDA_ALLOW_TOKEN_WITHOUT_TLS=1`.

Dependencies: nlohmann/json is required and is found with `find_package`; jwt-cpp and
toml++ (which reads the auth config file) are required only for OIDC. Each is downloaded
at a pinned version when the system does not provide it. For packaging or an air-gapped
build, set `-DUDA_FETCH_DEPENDENCIES=OFF` and provide them as system packages
(toml++ is `libtomlplusplus-dev`, `tomlplusplus-devel` or Homebrew `tomlplusplus`), or point
`FETCHCONTENT_SOURCE_DIR_<NAME>` at a local copy.

Verify what a built server actually has:

```
HELP::servermetadata()
```

## Configure, in stages

Do not enable everything at once. Each stage below is independently verifiable, and when
something breaks you want to know which layer it was.

### Stage 1 — TLS only, no tokens

```sh
export UDA_SERVER_TLS_MODE=server
export UDA_SERVER_TLS_CERT=/etc/uda/certs/server.cert.pem
export UDA_SERVER_TLS_KEY=/etc/uda/private/server.key.pem
```

The server reads the key as its service user, which is `uda` for the DEB and RPM packages (and for any
`UDA_INSTALL_LAYOUT=SYSTEM` install that does not set `UDA_SERVICE_USER`). A key that only root can read makes every
TLS connection fail under the packaged service. Make the key readable by that user, and the directory searchable:

```sh
chown root:uda /etc/uda/private /etc/uda/private/server.key.pem
chmod 0750 /etc/uda/private
chmod 0640 /etc/uda/private/server.key.pem
```

Client:

```sh
export UDA_CLIENT_TLS_MODE=server
export UDA_CLIENT_TLS_CA_CERT=/etc/uda/certs/ca.cert.pem
```

The server certificate must match the name clients connect to; see [Hostname verification]({{ '/authentication-tls' | relative_url }}#hostname-verification).

Use `mutual` instead of `server` if you want certificate-based client identity as well.
That needs `UDA_SERVER_TLS_CA_CERT` on the server and a certificate and key on each client.

Confirm a plain request works before continuing.

### Stage 2 — add OIDC, with a permissive policy

```sh
export UDA_SERVER_AUTHENTICATION=OIDC
export UDA_SERVER_OIDC_ISSUER=https://idp.example.org/realms/fusion
export UDA_SERVER_OIDC_AUDIENCE=uda
```

An audience is a claim policy, so this is already a real gate: it accepts any token minted
for UDA by that issuer. Confirm that a user with a token gets in and that a user without
one is refused with 700.

### Stage 3 — tighten to the rule you actually want

```sh
export UDA_SERVER_OIDC_REQUIRED_CLAIMS='groups:contains:/uda-users'
```

Now confirm the part that matters: **a valid token from someone outside that group is
refused with 705.** If you cannot demonstrate a refusal, you have not demonstrated a
policy.

## After the three stages

| Question | Page |
| --- | --- |
| Which order do I upgrade clients and servers in? | [Rolling out]({{ '/authentication-rollout' | relative_url }}) |
| What does the server fetch from the IdP, and how do I trust a private CA? | [Reaching the identity provider]({{ '/authentication-idp-access' | relative_url }}) |
| What do I rotate, monitor and alert on? | [Operating]({{ '/authentication-operations' | relative_url }}) |
| It does not work, or I want to test a live server | [Troubleshooting]({{ '/authentication-troubleshooting' | relative_url }}) |
| Which settings does a deployment normally set? | [Configuration reference]({{ '/authentication-reference' | relative_url }}#settings-a-deployment-normally-sets) |

## Where each old section went

| Former section | Now at |
| --- | --- |
| <a id="environment-reference"></a>Environment reference | [Configuration reference]({{ '/authentication-reference' | relative_url }}#settings-a-deployment-normally-sets) |
| <a id="rolling-it-out"></a>Rolling it out | [Rolling out]({{ '/authentication-rollout' | relative_url }}) |
| <a id="operating-it"></a>Operating it | [Operating]({{ '/authentication-operations' | relative_url }}) |
| <a id="logs"></a>Logs | [Operating]({{ '/authentication-operations' | relative_url }}#logs) |
| <a id="requests-to-the-idp"></a>Requests to the IdP | [Reaching the identity provider]({{ '/authentication-idp-access' | relative_url }}#requests-to-the-idp) |
| <a id="identity-provider-over-https"></a>Identity provider over HTTPS | [Reaching the identity provider]({{ '/authentication-idp-access' | relative_url }}#identity-provider-over-https) |
| <a id="the-server-cache"></a>The server cache | [Operating]({{ '/authentication-operations' | relative_url }}#the-server-cache) |
| <a id="key-rotation"></a>Key rotation | [Reaching the identity provider]({{ '/authentication-idp-access' | relative_url }}#key-rotation) |
| <a id="token-lifetime-bounds-the-session"></a>Token lifetime bounds the session | [Operating]({{ '/authentication-operations' | relative_url }}#token-lifetime-bounds-the-session) |
| <a id="when-it-does-not-work"></a>When it does not work | [Troubleshooting]({{ '/authentication-troubleshooting' | relative_url }}#when-it-does-not-work) |
| <a id="verifying-a-deployment"></a>Verifying a deployment | [Troubleshooting]({{ '/authentication-troubleshooting' | relative_url }}#verifying-a-deployment) |
