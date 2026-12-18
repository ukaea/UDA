---
layout: default
title: What is restricted
parent: Server sandboxing
grand_parent: Server Installation
nav_order: 3
---

# Scope and limitations
{:.no_toc}

The configured `uda_server` applies the policy. An embedded application runs its
fat client and plugins under the application's own filesystem policy.

UDA activates the policy during single-threaded startup, after opening its logs and
before initializing SSL and plugins. Restrictions cannot be removed by the confined
thread and are inherited by future children. Existing sibling threads are not
synchronized by this implementation. Already-open descriptors retain their access,
including the log streams; do not treat activation as revoking previously opened
files or established connections.

This implementation handles filesystem read, write, creation, removal, linking,
renaming, truncation and execution rights. It does not configure network restrictions,
resource limits, or all filesystem metadata operations, such as permission changes.
Newer Landlock ABIs have additional capabilities; UDA does not automatically enable
all of them. Creating character and block devices is denied even in writable roots.

Execute permission governs kernel execution of files. It does not prevent an allowed
interpreter from evaluating a readable script or prevent executable mappings of
readable libraries. Treat loaded native plugins as code running with the server's
remaining authority, not as mutually isolated components. See the
[kernel filesystem rights and limitations](https://docs.kernel.org/userspace-api/landlock.html#filesystem-flags).

Client authentication and authorization are separate concerns: a filesystem sandbox
limits what the process can access, not which client may request a particular dataset.
See [authentication]({{ '/authentication' | relative_url }}).
