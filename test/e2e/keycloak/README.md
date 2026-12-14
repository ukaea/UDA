# End-to-end authentication tests against a real Keycloak

Everything in `test/unit_tests/authentication` is offline: generated keys, injected JWKS,
mock HTTP fetchers. That is the right shape for unit tests, but it cannot catch a
mismatch between what UDA expects and what a real identity provider actually issues.

This suite closes that gap. It runs a disposable Keycloak with two fixed realms, mints real
tokens, and puts them through UDA's real verification code.

Everything here binds to loopback and uses fixed, well-known test credentials. It is for a
developer machine or a CI runner. Never expose it, and never reuse the realm.

### About the credentials in this directory

The client secret and the users' passwords are written down here on purpose: the realm is
created from this file when the container starts and destroyed with it, and both the tests
and this document have to name them to be usable. They grant access to nothing outside the
throwaway container.

They are declared in `.gitguardian.yaml` at the repository root, file by file, so that
secret scanning does not flag them while still catching anything added elsewhere. If these
tests ever need a real credential, it must come from the environment or a CI secret rather
than from a file in here.

## Running it

```sh
./gen-test-certs.sh              # once: a throwaway CA and server certificate in ./certs
./trust-test-ca.sh               # once, Linux, needs root: the system store trusts that CA (see below)
docker compose up -d --build     # Keycloak (HTTPS) + the dummy authorisation service
UDA_INSTALL=/path/to/install ./run_matrix.sh
docker compose down
./trust-test-ca.sh --remove
```

### The rig is TLS end to end

Keycloak is served over HTTPS (`https://localhost:8443`, issuer `https://localhost:8443/realms/<realm>`), the UDA server
runs server-only TLS, and the client verifies it against the test CA. There is no cleartext-token or plain-HTTP override
anywhere in the rig: `UDA_ALLOW_TOKEN_WITHOUT_TLS` and `UDA_SERVER_OIDC_ALLOW_HTTP` are never set. A client with TLS
switched off refuses to send its token (710), and the matrix checks that.

One step is a concession: the UDA server fetches Keycloak's discovery document and keys with libcurl and verifies the
certificate against the **system** trust store. UDA has no setting that points that fetch at another CA bundle, and
libcurl does not read `SSL_CERT_FILE` where its CA path is compiled in (Debian and Ubuntu). So `trust-test-ca.sh` installs
the rig's throwaway CA into the system store, and `run_matrix.sh` refuses to start without it. `docker compose` mounts
`./certs` into Keycloak. Set `KEYCLOAK_HOST` (and generate the certificates with the same value) to reach Keycloak by
another name, for example from a container on the same network.

`UDA_INSTALL` is an install prefix from a build with `-DENABLE_OIDC_AUTH=ON`
(`cmake --install`). Given one, the suite starts a real UDA server, drives real requests
through it, and asserts on the audit log. Without one, the token and claim-policy groups
still run and the connection group reports SKIP.

Configure the build with `-DCMAKE_INSTALL_PREFIX` set to the same directory you pass as
`UDA_INSTALL`. The installed `udaserver.cfg` names its paths from the prefix the build was
*configured* with, so `cmake --install --prefix <elsewhere>` gives a server that cannot find
its plugin configuration, and every connection test fails with "No such file or directory".

The rig listens on 8443 (Keycloak) and 8765 (authorisation service). If either is taken,
choose others and export them for every command:

```sh
export KEYCLOAK_PORT=18443 AUTHZ_PORT=18765
docker compose up -d --build
UDA_INSTALL=/path/to/install ./run_matrix.sh
docker compose down
```

`run_matrix.sh --list` shows the scenario groups without running them.

The claim-policy scenarios need `uda_token_check`, which is built as part of any
`-DENABLE_OIDC_AUTH=ON` build. The script finds it automatically in the usual build
directories, or set `UDA_TOKEN_CHECK` to its path. Without it the token-shape checks
still run and the policy decisions are skipped — which is most of the point of the suite,
so the skip is loud.

## The realm

Two human users, and the difference between them is the whole design.

| | alice | adam |
| --- | --- | --- |
| Enabled, real credentials | yes | yes |
| Authenticates against Keycloak | yes | yes |
| Gets a signed token for audience `uda` | yes | yes |
| Realm role | `uda-user` | `uda-observer` |
| Group | `/uda-users` | `/uda-observers` |

**alice is authorised. adam is authenticated but not authorised.**

This pair exists to keep the two concepts apart. Adam is not an attacker and not a
mistake: he is a legitimate member of the organisation who simply is not in the group UDA
requires. His token is signed by the same issuer, for the same audience, with the same
algorithm, and is equally unexpired. The only thing that differs is a claim value.

That matters for two reasons:

- It proves the claim policy compares *values* rather than merely checking that a claim is
  present. Adam is in `/uda-observers`, so the `groups` claim exists in his token — the
  refusal message is "Claim 'groups' does not contain '/uda-users'", not "claim is
  missing". An implementation that only tested presence would wrongly admit him.
- It proves the refusal is about the policy and not about adam. The suite also runs his
  token against a `groups:contains:/uda-observers` policy, which accepts him.

There is also a `service` client-credentials account for the non-interactive case.

## The partner realm

A second realm, `uda-partner`, is a second identity provider: a different issuer with its
own signing keys. It exists for the multi-provider tests, where one server trusts both
realms through an auth config file (`UDA_SERVER_AUTH_CONFIG`), each with its own claim
policy.

| | pat | sam |
| --- | --- | --- |
| Realm role | `partner-reader` | — |
| Group | — | `/uda-users` |
| Partner policy (`realm_access.roles:contains:partner-reader`) | accepted | refused |

sam is the trap. Its `/uda-users` group, in the partner realm, has the same name as the
group the *site* realm's policy requires. A server that matched a token to the wrong
provider, or applied the wrong provider's policy, would let sam in. The suite asserts that
it does not.

```sh
./mint-token.sh pat
./mint-token.sh sam
```

## Minting tokens by hand

```sh
UDA_AUTH_TOKEN=$(./mint-token.sh alice) && export UDA_AUTH_TOKEN
./mint-token.sh adam
./mint-token.sh service
```

The script prints only the token. It needs `curl` and `jq`.

Inspect one with Keycloak's introspection endpoint:

```sh
curl -fsS -u uda-client:uda-test-secret \
  -d "token=$UDA_AUTH_TOKEN" \
  --cacert certs/ca.pem https://localhost:8443/realms/uda-test/protocol/openid-connect/token/introspect \
  | jq '{active, username, aud, scope, exp}'
```

## Checking a token the way the server would

`uda_token_check` calls the same `authenticate()` the server calls, so its verdict is the
server's verdict:

```sh
uda_token_check --token "$UDA_AUTH_TOKEN" \
  --issuer https://localhost:8443/realms/uda-test \
  --audience uda \
  --required-claims 'groups:contains:/uda-users'
```

Exit status: `0` accepted, `2` refused (the UDA error code and reason are printed), `3`
usage or internal error. The system must trust the rig CA (`trust-test-ca.sh`). `--allow-http` exists for an issuer
that serves plain HTTP; the rig does not use it, and a real deployment must not set it.

## Running a UDA server by hand

`run_matrix.sh` starts and stops a server itself, but it is often more useful to leave one
running and poke at it.

```sh
./run_server.sh --install /path/to/install --port 56570 --mode oidc
```

`server_env.sh` holds the configuration: it sources the installed `udaserver.cfg` and then
layers the test overrides on top, which is how a deployment layers `machine.d` config over
the defaults. `--mode none` starts the same server with no authentication, which is the
baseline to reach for when something fails and you need to know whether the transport or
the auth is at fault. `--mode multi` reads its providers from the TOML file named by
`UDA_E2E_AUTH_CONFIG`, as a deployment does with `UDA_SERVER_AUTH_CONFIG`:

```sh
cat > /tmp/auth.toml <<'TOML'
[[oidc.provider]]
name            = "site"
issuer          = "https://localhost:8443/realms/uda-test"
audience        = "uda"
required_claims = ["groups:contains:/uda-users"]

[[oidc.provider]]
name            = "partner"
issuer          = "https://localhost:8443/realms/uda-partner"
audience        = "uda"
required_claims = ["realm_access.roles:contains:partner-reader"]
TOML
UDA_E2E_AUTH_CONFIG=/tmp/auth.toml ./run_server.sh --install /path/to/install --mode multi
```

On a Landlock build, `server_env.sh` also adds the install's libraries and the auth
config file to the sandbox's read-only paths, since both may lie outside what the
installed `udaserver.cfg` grants.

Then, from another terminal:

```sh
export UDA_HOST=127.0.0.1 UDA_PORT=56570
UDA_AUTH_TOKEN=$(./mint-token.sh alice) uda_connect_check   # OK
UDA_AUTH_TOKEN=$(./mint-token.sh adam)  uda_connect_check   # REFUSED code=705
uda_connect_check                                           # REFUSED code=700
```

`uda_connect_check --repeat N` issues N requests on one connection, which is the path that
re-sends and re-decodes the client block, bearer token included.

### Why there is an inetd shim

The UDA server is not a daemon. It handles exactly one connection, on file descriptor 0,
and exits; in production inetd or systemd socket activation arranges that. `inetd_shim.py`
reproduces the same contract in about forty lines, because systemd is not available on
macOS and because depending on it would make the suite unrunnable on a developer machine.

The fork-per-connection shape is not a convenience. It is the model the server is written
against, and several behaviours the suite asserts on depend on it: each refusal record
naming its own `server_pid`, the audit log surviving across connections, and one
authentication per connection.

### What the connection group proves

The offline tests verify tokens. This group verifies a system:

- a protocol-11 handshake carrying the authentication block
- the server-side OIDC gate, and that a refusal reaches the client as the documented
  numeric code rather than a generic protocol failure
- that a refusal is written to `refused_requests.log`, with the right reason code
- that records from separate connections **accumulate**. The log is opened in append mode
  precisely because the server forks per connection; a truncating open would let each new
  connection erase its predecessor's evidence, and this assertion is what would catch that
  regressing
- that a successful connection leaves no refusal record
- that a token from an issuer the server is not configured for is refused with 707

### What the multi-provider group proves

A second server, configured from a TOML file that trusts both realms:

- a token from either realm is accepted, and each is held to its own realm's policy —
  sam, who would pass the site policy, is refused by the partner one
- the file is read for every connection: removing the partner provider refuses pat on
  issuer (707) on the next connection, while alice is unaffected
- a mistake in the file refuses every token (701), and the server log names the file,
  line and key

This group needs `UDA_INSTALL`, because it rewrites the config between connections; it is
skipped against an external server.

## The authorisation service

`authz_server.py` is a dummy AuthZEN policy decision point (PDP) that `TESTPLUGIN::authorise()`
calls. It mirrors the request handling of the
[IMAS AuthZEN reference server](https://github.com/jholloc/imas_authzen_server): it listens
on `127.0.0.1:8765`, implements `POST /access/v1`, requires `subject.type` `user`,
`resource.type` `IDS` and `action.name` `can_read` (400 otherwise), and echoes
`X-Request-ID`. It answers `{"decision": true}` only when `subject.id` is the configured
email address, `{"decision": false}` otherwise. Unlike the reference it also rejects a
`subject`, `resource`, `action` or `context` that is not a JSON object. It never logs
request bodies.

```sh
curl -fsS -X POST -H 'Content-Type: application/json' \
  --data '{"subject":{"type":"user","id":"alice@example.com"},"resource":{"type":"IDS","id":"summary"},"action":{"name":"can_read"}}' \
  http://127.0.0.1:8765/access/v1     # {"decision": true}
```

Change who it allows with `AUTHZ_ALLOWED_SUBJECT`. It does not verify JWTs and is not an
access control service.

For the UDA server:

```sh
export UDA_TESTPLUGIN_AUTHZ_URL=http://127.0.0.1:8765        # PDP base URL
# UDA_TESTPLUGIN_AUTHZ_PATH defaults to /access/v1; UDA_TESTPLUGIN_AUTHZ_CLAIM defaults to email
```

The plugin function is `TESTPLUGIN::authorise()`. TESTPLUGIN is a test plugin: the default plugin registry does not register it, so `server_env.sh` points `UDA_PLUGIN_CONFIG` at `udaPlugins.test.conf` (beside `udaPlugins.conf`) when that file exists.

## Admin console

<https://localhost:8443/admin/>, `admin` / `admin-test-password`.
