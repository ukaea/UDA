---
layout: default
title: Claims in plugins
parent: Authentication
nav_order: 9
---

# Verified claims in plugins
{:.no_toc}

The verified token payload is available to plugins through the plugin interface:

| Function | Use |
| --- | --- |
| `authPayloadValue(key, pi)` | exact top-level claim name |
| `authPayloadPath(path, pi)` | claim path with nesting and array indexing |
| `authPayloadContains(path, value, pi)` | membership in an array claim or a space-delimited claim |
| `authPayloadJSONString(pi)` | every claim, as a JSON object |

The claims are the token payload exactly as the issuer signed it. `authPayloadJSONString`
returns it with every claim keeping its JSON type (`exp` a number, `email_verified` a
boolean, `realm_access` an object), so it can be parsed and forwarded as-is. The other
functions return text: a string claim as-is, anything else as its JSON serialisation
(`realm_access.roles` → `["uda-user","offline_access"]`).

Returned pointers stay valid for the life of the request's claims, so a plugin can hold
several results at once (the subject while it reads the roles, say). On plugin invocation
paths that carry no authenticated token, the payload is null and every function returns
nothing rather than reading uninitialised memory.

The payload is carried in an `auth_payload` field added at the end of
`IDAM_PLUGIN_INTERFACE`, which is interface version 2 (`UDA_PLUGIN_INTERFACE_VERSION`).
The interface version is negotiated per plugin, like the client/server protocol version:
the server calls each plugin with the lower of version 2 and the interface version the
plugin is registered with, the sixth column of its `udaPlugins.conf` entry:

```
HELP, function, helpPlugin, libhelp_plugin.so, *, 2, 1, 1, Service Discovery, HELP::services()
```

A plugin registered as version 1 (the default, and what existing configuration files say)
is called with version 1 exactly as before, and the claim helpers return nothing for it. To
give a plugin the claims, rebuild it against these headers with
`THISPLUGIN_MAX_INTERFACE_VERSION` 2 and register it as version 2. In-tree plugins built
with the `uda_plugin()` CMake function take this from its `INTERFACE_VERSION` argument; the
HELP, BYTES, UDA and template plugins are registered as version 2.

A plugin registered for a newer interface than the server implements is refused with an
error instead of being called. A plugin that calls another (`callPlugin`) gives it at most
the version it was itself given, so a version-1 plugin cannot pass the claims on.

An upgraded installation that keeps its existing `udaPlugins.conf` keeps calling every
plugin with version 1, so `TESTPLUGIN::authorise()` reports no verified token until the TESTPLUGIN
entry is changed to 2.

UDA authenticates the token and exposes its claims. Authorisation — deciding what a given
subject may read — remains the responsibility of server and plugin code.

## Diagnostics

`HELP::servermetadata()` reports what the server was compiled with (`tls_support`,
`oidc_support`, and so on), its version and its plugin interface version. It is the
fastest way to tell "the server ignores my token" from "the server was not built with
authentication support". It deliberately reports nothing about the run-time TLS or token
configuration; the refusal code a client receives and the server log cover that.

`TESTPLUGIN::authorise()` exercises the claim-to-authorisation-service path against an external
policy decision point (PDP), using the OpenID AuthZEN Access Evaluation request and
response. It sends `POST {UDA_TESTPLUGIN_AUTHZ_URL}{UDA_TESTPLUGIN_AUTHZ_PATH}` with the token claim
named by `UDA_TESTPLUGIN_AUTHZ_CLAIM` (default `email`) as `subject.id`, `IDS`/`summary` as the
resource, `can_read` as the action, and the verified claims under `context.claims`. It
reports `authorised` only when the reply is `{"decision": true}`.

`UDA_TESTPLUGIN_AUTHZ_PATH` defaults to `/access/v1`, the path served by the
[IMAS AuthZEN reference server](https://github.com/jholloc/imas_authzen_server). A PDP
that uses the AuthZEN 1.0 specification path needs
`UDA_TESTPLUGIN_AUTHZ_PATH=/access/v1/evaluation`. The request is never redirected, because
its body carries the caller's claims.

It is a test and demonstration function, not an access control mechanism. It is part of TESTPLUGIN, not the
HELP plugin, so that the default plugin set has no HTTP client and no environment variables that call out from
the server. TESTPLUGIN is installed but is not registered unless an administrator adds it to the plugin
configuration (the Keycloak test rig and the OIDC demo do).
