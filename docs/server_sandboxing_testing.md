---
layout: default
title: Testing and troubleshooting
parent: Server sandboxing
grand_parent: Server Installation
nav_order: 5
---

# Choosing, testing and troubleshooting
{:.no_toc}

## Choosing a deployment approach

For a conventional Linux service, a practical starting point is a dedicated account,
a restricted systemd service, and UDA's Landlock policy for data and scratch paths.
Keep existing AppArmor or SELinux protection if the site uses it. Use a container or
VM where controlling the filesystem view, dependencies or network boundary is also
part of the deployment requirement.

Exercise the deployed combination with representative plugins, certificates and
data mounts. Verify both successful permitted requests and denied access outside
the policy, including writes and execution. When diagnosing a denial, check UDA's
logs, service sandbox settings, mount permissions and host security audit logs:
relaxing a UDA path grant cannot resolve a denial imposed by another layer.

## Troubleshooting

| Symptom | Cause | Details |
| --- | --- | --- |
| The server exits at start; the client reports only a closed connection or protocol error | The policy could not be parsed or applied. The cause is in the server's stderr (`server.log` in the log directory with the supplied `udaserver.sh`: `etc` of the install with the `LEGACY` layout, normally `/var/log/uda` with `SYSTEM`) and in `Error.log` when `UDA_LOG_LEVEL` enables logging | [Configuring Landlock]({{ '/server_sandboxing_configuring' | relative_url }}) |
| The server refuses to start in a build without Landlock | `UDA_LANDLOCK=ON`, or a non-empty path list, requests a policy the build cannot apply | [Configuring Landlock]({{ '/server_sandboxing_configuring' | relative_url }}) |
| The server refuses to start with a Landlock build | A value of `UDA_LANDLOCK` that is not `on`, `true`, `yes`, `1`, `off`, `false`, `no` or `0` (a typo, for example) | [Configuring Landlock]({{ '/server_sandboxing_configuring' | relative_url }}) |
| Requests for files without extensions fail with "Unable to Identify the File's Format" (system error 13, EACCES) | Missing execute grants for `/bin/sh`, `head`, the dump programs and the ELF interpreter, or no read/write grant for `/dev/null` | [Starter and hand-written policy]({{ '/server_sandboxing_policy' | relative_url }}#writing-a-policy-by-hand) |
| Every TLS handshake fails, or every bearer token is refused (701) | A certificate, key, CA, CRL or auth config file is not readable under the policy | [Starter and hand-written policy]({{ '/server_sandboxing_policy' | relative_url }}) |
| Every identity-provider fetch fails with 702 or 703 | The CA bundle or trust store is not readable under the policy. This is not caught when the server starts | [Reaching the identity provider]({{ '/authentication-idp-access' | relative_url }}#identity-provider-over-https) |
| A denial remains after you grant the path | Another layer (service sandbox, mount, AppArmor or SELinux) denies it | Choosing a deployment approach, above |

## Testing from Linux or macOS

The permission tests run each policy in a child process so the test runner can clean
up without weakening enforcement. On Linux, they can be built without UDA's other
dependencies:

```sh
cmake -S test/landlock -B /tmp/uda-landlock-tests
cmake --build /tmp/uda-landlock-tests
ctest --test-dir /tmp/uda-landlock-tests --output-on-failure
```

On macOS, run the same tests inside a Linux container (Docker or Podman), for example:

```sh
docker run --rm -v "$PWD:/src:ro" ubuntu:24.04 sh -c '
  apt-get update && apt-get install -y cmake g++ &&
  cmake -S /src/test/landlock -B /tmp/build &&
  cmake --build /tmp/build &&
  ctest --test-dir /tmp/build --output-on-failure'
```

The container VM's kernel must support and enable Landlock ABI 3 or newer; newer
headers inside a container do not upgrade that kernel. Tests fail instead of being
silently skipped if enforcement is unavailable. Full UDA builds with Landlock enabled
also register these tests under `build/test/landlock`, plus a real server/plugin
request test when Python 3, the shared client and the help plugin are available.
Linux CI runs them with enforcement enabled. Builds without Landlock instead register
`Landlock_server_plugin_disabled`, which checks that a configured policy stops the
server from starting; macOS CI runs it.
