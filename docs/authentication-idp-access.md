---
layout: default
title: Reaching the identity provider
parent: Deployment
grand_parent: Authentication
nav_order: 2
---

# Reaching the identity provider
{:.no_toc}

What the server fetches from the identity provider, how to trust a private CA, and what happens when the IdP is down or its keys rotate.

## Calls to the identity provider

Discovery and key-set fetches time out after 2 s to connect and 5 s in all (they were 10 s and 30 s), because a
connection that has not authenticated can cause one. A token that is not a well-formed JWT with a supported
asymmetric algorithm is refused before anything is fetched, and the key set is re-fetched for an unknown key id only
when it came from the cache (a set fetched a moment ago cannot be stale). A refused client is told a fixed sentence
ending `[reason=<REASON_CODE>]`; the detail is in `refused_requests.log` on the server.

## Requests to the IdP

The server is started per connection by inetd or systemd socket activation, and each
connection verifies one token in a fresh process. Nothing is cached between connections,
so **every connection fetches from the IdP** before it is served:

- the discovery document (`<issuer>/.well-known/openid-configuration`), unless
  `UDA_SERVER_OIDC_JWKS_URI` (or `jwks_uri` in the config file) is set; then
- the signing keys (JWKS).

Two consequences for a deployment:

- **Set the JWKS URI.** It removes the discovery request, so each connection makes one
  request to the IdP instead of two. For Keycloak it is
  `<issuer>/protocol/openid-connect/certs`; the `jwks_uri` field of the discovery document
  gives it for any IdP.
- **The IdP is on every connection's critical path.** Its latency is added to each
  connection, and while it is unreachable every client is refused with 709
  (`IDP_UNREACHABLE`, audit reason `OIDC_IDP_UNREACHABLE`). Monitor it as a dependency of
  the UDA service, and keep the network path between them short.

`UDA_SERVER_OIDC_JWKS_CACHE_TTL` governs the in-process key cache. Under inetd that cache
lives for one connection and is never reused, so the setting has no practical effect there.

## Identity provider over HTTPS

The discovery document and the JWKS are fetched with libcurl over HTTPS, and the IdP's
certificate is checked against a trust store. An untrusted certificate fails the fetch: 702
(`DISCOVERY_FAILED`) when it is the discovery document, 703 (`JWKS_FETCH_FAILED`) when it is
the JWKS, which is the case when `UDA_SERVER_OIDC_JWKS_URI` is set, or when the discovery
document points at a different host.

**IdP with a private CA: set a CA bundle.** This is the recommended route. Point
`UDA_SERVER_OIDC_CA_BUNDLE` at a PEM file holding the CA certificate(s) that sign the IdP's
certificate, or set `ca_bundle` on a provider in the auth config file. A provider's
`ca_bundle` wins; the environment variable is the default for a provider with none, and an
empty value counts as unset. The bundle **replaces** the system store for that provider's
discovery and JWKS fetches, redirects included, so public CAs are not trusted for it. The
exception is libcurl built with the old NSS backend (curl before 8.3), where the bundle adds
to the NSS database instead of replacing it. Use an absolute path, and make sure the file
and its directories cannot be written by untrusted users: whoever can change the bundle
decides which IdP the server trusts. A bundle that is missing or unreadable makes the
server refuse every bearer token with 701 (`CONFIG_INVALID`); the path appears only in the server log. Nothing needs
installing in the system trust store.

**No bundle set: the system CA store.** Behaviour is as before: UDA sets no CA file or
directory, and libcurl uses the default compiled into the host's build. Environment variables
such as `CURL_CA_BUNDLE` and `SSL_CERT_FILE` should not be relied on (the first is read only
by the `curl` tool, the second depends on the libcurl build). An IdP whose certificate is
issued by a private CA can alternatively be trusted by installing that CA in the system
trust store, but that trusts it for everything on the host; prefer the bundle.

On a server built with `ENABLE_LANDLOCK=ON`, the trust store, or the CA bundle, must also be
readable under the sandbox policy. The starter policy grants the common system trust stores:
`/etc/ssl`, `/etc/pki`, `/usr/share/ca-certificates`, `/usr/local/share/ca-certificates`,
`/etc/ca-certificates` and `/var/lib/ca-certificates`. A CA bundle kept outside the configuration directory and the trust stores above, and a
trust store kept anywhere else or reached through a symlink that points elsewhere (Landlock
checks the resolved path), must be added to `UDA_LANDLOCK_READONLY_PATHS`. The server does
not detect a missing entry when it loads the configuration: every fetch fails instead, with 702 or 703, like
an untrusted certificate; the Landlock error appears only in the server log.

Every URL must be `https`, including the `jwks_uri` the discovery document publishes. An
`http` URL is refused with 701 (`CONFIG_INVALID`) unless `UDA_SERVER_OIDC_ALLOW_HTTP=1` is
set, which is for testing only. A redirect to an `http` URL is not followed and fails the
fetch like a certificate problem (702 or 703). An IdP behind a TLS
reverse proxy must therefore know its public `https` address. For Keycloak, set
`KC_HOSTNAME=https://<public host>` and `KC_PROXY_HEADERS=xforwarded`. Then check the URLs
in `<issuer>/.well-known/openid-configuration`:

```sh
curl -s https://idp.example.org/realms/fusion/.well-known/openid-configuration | grep -o '"jwks_uri":"[^"]*"'
```

## Key rotation

Because the keys are fetched for each connection, a rotation at the IdP is picked up by the
next connection. A token signed with a key id the fetched key set does not contain triggers
one immediate refetch, which covers a rotation that lands between the two. Only a rotation
faster than that can fail, and it fails closed.
