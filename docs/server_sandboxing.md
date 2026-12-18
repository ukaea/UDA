---
layout: default
title: Server sandboxing
parent: Server Installation
has_children: true
nav_order: 8
---

# Server sandboxing
{:.no_toc}

UDA's optional Landlock policy limits filesystem access inside the Linux server.
System administrators can combine it with service-manager restrictions, mandatory
access control, or container isolation. This page explains which boundary each
control establishes and how to configure UDA's guardrail.

## In-process guardrail and deployment policy

**In-process** describes where UDA activates Landlock; the Linux kernel enforces the
installed rules. UDA reads the configured paths during startup, creates the ruleset,
and restricts itself before SSL and plugin initialization. A subsequent plugin bug
cannot simply turn that policy off. However, the server executable, its initial
library loading, log creation and other work before activation are outside this
particular guardrail. The shell startup script runs before it as well.

An **external runtime policy** is established by the service manager, a sandbox
launcher or the host's security policy. It can constrain the launcher and server
before UDA reaches its own initialization code, and can operate without a
Landlock-enabled UDA build. Its coverage depends on the mechanism and policy.

Landlock is a general Linux facility and can also be used by external launchers;
UDA's implementation embeds the setup in the server so its permission classes are
part of UDA configuration. Changing those environment variables requires launching
new server processes. They do not modify an already installed ruleset.

| Control | Who configures it | What it covers |
| --- | --- | --- |
| `UDA_DOWNLOADABLE_PATHS` (formerly `UDA_ALLOWED_PATHS`) | UDA administrator | Which files clients may request from plugins that return file contents, such as `bytes`; an application-level check, not a kernel boundary for arbitrary plugin I/O |
| UDA Landlock variables | UDA administrator; enforced by the kernel after UDA applies them | Selected filesystem operations by the calling thread and future children |
| systemd sandbox settings | Service administrator | Service launch environment, filesystem namespaces and optional resource/syscall restrictions |
| AppArmor or SELinux policy | Host administrator | Kernel-enforced mandatory access control for the deployed process/domain |
| Bubblewrap or container runtime | Launcher/deployment administrator | Filesystem and other isolation selected by the runtime configuration |
| macOS Seatbelt profile | Native macOS launcher/application | macOS process restrictions; a separate implementation from Landlock |

Use a dedicated service account and ordinary file ownership/permissions in every
case. A sandbox grant does not override those permissions. When multiple controls
apply, an operation must satisfy all of them: adding a Landlock writable path does
not make a read-only container mount writable or bypass an AppArmor denial.
Landlock is designed to coexist with other Linux security policies; see the
[kernel overview](https://docs.kernel.org/userspace-api/landlock.html).

Protect the executable, plugin libraries, startup scripts and configuration from
modification by untrusted users. The environment is trusted deployment input: an
administrator can omit UDA's policy variables before launch, and a modified server
could omit its own guardrail. An independently managed external policy can retain
a boundary in those cases.

## In short

1. Build with `-DENABLE_LANDLOCK=ON` ([Configuring Landlock]({{ '/server_sandboxing_configuring' | relative_url }})). A Landlock build enforces a policy on every server start unless `UDA_LANDLOCK` is off, and the policy fails closed.
2. The installed `etc/udaserver.cfg` sets a starter policy. Append your data directories, and anything your plugins read, write or run, in a file sourced after `udaserver.cfg`, such as `etc/machine.d/<host>.cfg` or `etc/plugins.d/*.cfg`, for example `UDA_LANDLOCK_READONLY_PATHS+=":/srv/uda/data"` ([Starter and hand-written policy]({{ '/server_sandboxing_policy' | relative_url }})).
3. Keep `UDA_DOWNLOADABLE_PATHS` to data directories: Landlock does not replace it.
4. Test permitted and denied access ([Testing and troubleshooting]({{ '/server_sandboxing_testing' | relative_url }})).

## Pages in this section

| Question | Page |
| --- | --- |
| How do I enable and configure the Landlock policy? | [Configuring Landlock]({{ '/server_sandboxing_configuring' | relative_url }}) |
| What does the shipped policy grant, and how do I write my own? | [Starter and hand-written policy]({{ '/server_sandboxing_policy' | relative_url }}) |
| What does it not restrict? | [What is restricted]({{ '/server_sandboxing_scope' | relative_url }}) |
| What else can I combine it with (systemd, AppArmor, SELinux, containers, seccomp, macOS)? | [Alternatives]({{ '/server_sandboxing_alternatives' | relative_url }}) |
| How do I choose an approach, test it, and diagnose a denial? | [Testing and troubleshooting]({{ '/server_sandboxing_testing' | relative_url }}) |

## Where each old section went

| Former section | Now at |
| --- | --- |
| <a id="configuring-udas-landlock-policy"></a>Configuring UDA’s Landlock policy | [Configuring Landlock]({{ '/server_sandboxing_configuring' | relative_url }}#configuring-udas-landlock-policy) |
| <a id="the-shipped-starter-policy"></a>The shipped starter policy | [Starter and hand-written policy]({{ '/server_sandboxing_policy' | relative_url }}#the-shipped-starter-policy) |
| <a id="writing-a-policy-by-hand"></a>Writing a policy by hand | [Starter and hand-written policy]({{ '/server_sandboxing_policy' | relative_url }}#writing-a-policy-by-hand) |
| <a id="scope-and-limitations"></a>Scope and limitations | [What is restricted]({{ '/server_sandboxing_scope' | relative_url }}#scope-and-limitations) |
| <a id="alternatives-and-complementary-controls"></a>Alternatives and complementary controls | [Alternatives]({{ '/server_sandboxing_alternatives' | relative_url }}#alternatives-and-complementary-controls) |
| <a id="systemd-service-sandboxing"></a>systemd service sandboxing | [Alternatives]({{ '/server_sandboxing_alternatives' | relative_url }}#systemd-service-sandboxing) |
| <a id="apparmor-and-selinux"></a>AppArmor and SELinux | [Alternatives]({{ '/server_sandboxing_alternatives' | relative_url }}#apparmor-and-selinux) |
| <a id="bubblewrap-containers-and-virtual-machines"></a>Bubblewrap, containers and virtual machines | [Alternatives]({{ '/server_sandboxing_alternatives' | relative_url }}#bubblewrap-containers-and-virtual-machines) |
| <a id="seccomp"></a>Seccomp | [Alternatives]({{ '/server_sandboxing_alternatives' | relative_url }}#seccomp) |
| <a id="macos-seatbelt-and-app-sandbox"></a>macOS Seatbelt and App Sandbox | [Alternatives]({{ '/server_sandboxing_alternatives' | relative_url }}#macos-seatbelt-and-app-sandbox) |
| <a id="choosing-a-deployment-approach"></a>Choosing a deployment approach | [Testing and troubleshooting]({{ '/server_sandboxing_testing' | relative_url }}#choosing-a-deployment-approach) |
| <a id="testing-from-linux-or-macos"></a>Testing from Linux or macOS | [Testing and troubleshooting]({{ '/server_sandboxing_testing' | relative_url }}#testing-from-linux-or-macos) |
