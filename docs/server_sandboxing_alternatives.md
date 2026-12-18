---
layout: default
title: Alternatives
parent: Server sandboxing
grand_parent: Server Installation
nav_order: 4
---

# Alternatives and complementary controls
{:.no_toc}

There is no single Linux command that is a direct equivalent of macOS Seatbelt.
Choose according to whether the requirement is a service filesystem policy,
centrally enforced access control, or a more isolated execution environment.
The following are administrator choices, not extra backends selected by UDA's
Landlock variables.

## systemd service sandboxing

For a systemd deployment, settings in the service unit or a drop-in can constrain
the service without changing UDA. `ProtectSystem=strict` makes most of the filesystem
read-only; use `ReadWritePaths=` or managed state/log directories for writable areas.
**Read-only does not mean unreadable**: use `InaccessiblePaths=` or a deliberately
restricted filesystem view when confidential paths must be hidden.

`ProtectHome=`, `PrivateTmp=` and `NoNewPrivileges=` address additional service
requirements. Private temporary directories change what `/tmp` means to the
service; align UDA's scratch paths with that view. Availability and behavior depend
on the installed systemd, kernel and whether this is a system or user service.
Consult the [systemd execution-environment reference](https://www.freedesktop.org/software/systemd/man/latest/systemd.exec.html).

Apply settings to the service template that launches UDA's socket-activated workers,
not just the listening socket unit. Preserve `StandardInput=socket`. Account for the
startup script's dependencies and writes before locking down its filesystem. In
particular, UDA's supplied script writes startup/server logs under the install
prefix's `etc` directory; relocate those outputs or explicitly permit their directory.
A systemd policy can protect this earlier startup phase while Landlock narrows the
server's subsequent filesystem access.

## AppArmor and SELinux

[AppArmor](https://apparmor.net/) uses process profiles, including pathname-oriented
file rules. It suits sites that already manage application profiles and want an
administrator-enforced boundary covering UDA and its executable transitions.
Ensure the relevant profile is loaded in enforcing mode; merely having AppArmor
installed is insufficient.

[SELinux](https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/9/html/using_selinux/getting-started-with-selinux_using-selinux)
uses labels, process domains and policy rules. It suits deployments with established
SELinux policy management, particularly when access should follow labeled resources
rather than only installation paths. Check file labels, domain transitions and
actual enforcing status. Both approaches require a policy adapted to the plugins,
data mounts and network access of the deployment.

## Bubblewrap, containers and virtual machines

[Bubblewrap](https://github.com/containers/bubblewrap) constructs a restricted
execution environment using Linux namespaces and selected mounts. It can wrap a
server without changing its code; the supplied arguments determine the boundary,
and user-namespace availability varies across hosts.

A [container runtime](https://docs.docker.com/engine/security/) can expose only selected
data mounts, make the root filesystem read-only, and provide separate network and
resource configuration. Containers share their Linux host kernel; broad writable
host mounts or privileged execution weaken isolation. A virtual machine adds a
separate guest kernel, at the cost of managing that guest and its data access.

Landlock can provide an additional filesystem restriction inside these environments.
Paths are interpreted as seen by the server, so write the policy using container
paths. The runtime must permit the required syscalls, and the host or guest Linux
kernel must enable the required Landlock ABI. Installing headers in a container
cannot add kernel support.

## Seccomp

[Seccomp filters](https://docs.kernel.org/userspace-api/seccomp_filter.html) restrict
system calls and scalar arguments. They complement filesystem restrictions by
reducing the available kernel interface, but cannot safely dereference a pathname
argument to implement a file allowlist. UDA's production Landlock setup does not
install a seccomp filter. A service or runtime can add one, provided it permits
Landlock setup and the calls needed by UDA and its plugins.

## macOS Seatbelt and App Sandbox

Seatbelt is macOS's kernel sandbox mechanism. A profile can restrict filesystem,
network and other process operations. An external launcher can use:

```sh
sandbox-exec -f uda-development.sb /path/to/uda_server
```

This illustrates where a separately maintained policy would be applied; UDA does
not ship `uda-development.sb` or translate its Landlock variables into a Seatbelt
profile. The profile must allow the loader, libraries, system services, files and
connections required by the chosen launch command. Chromium documents its own
[Seatbelt integration](https://github.com/chromium/chromium/blob/main/sandbox/mac/README.md).

The `sandbox-exec(1)` and `sandbox_init(3)` interfaces are deprecated in Apple's
macOS manuals. Their deprecation is distinct from removal of Seatbelt enforcement:
these interfaces are still present on macOS 26.3.1. Check `man sandbox-exec`,
`man 3 sandbox_init` and availability on the target release; do not assume indefinite compatibility.
Apple directs application developers to [App Sandbox](https://developer.apple.com/documentation/security/app-sandbox),
which uses signing entitlements and an application/container model. It is not
restricted to Mac App Store distribution, but does not provide a drop-in replacement
for UDA's arbitrary server path-list configuration.

For Linux production and macOS development, native builds with Landlock disabled
remain useful for ordinary work. Run the actual Landlock tests in a Linux VM or
container; a successful Seatbelt test is not evidence that the Linux policy works.
