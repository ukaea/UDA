---
layout: default
title: Configuring Landlock
parent: Server sandboxing
grand_parent: Server Installation
nav_order: 1
---

# Configuring UDA's Landlock policy
{:.no_toc}

Build with `-DENABLE_LANDLOCK=ON`. Configuration requires Linux headers providing
Landlock ABI 3 definitions, and enforcement requires an enabled kernel
implementation with ABI 3 or newer. UDA fails startup if a requested policy cannot
be enforced, rather than dropping restrictions unsupported by the kernel. The build
option defaults to `OFF`; explicitly enabling it for a non-Linux target is an error.

A Landlock build enforces a policy on every server start unless it is switched off,
and the policy **fails closed**: the server can only open what the path lists grant.
`UDA_LANDLOCK` controls enforcement. It takes the same case-insensitive values as other
UDA switches such as `UDA_SERVER_SSL_AUTHENTICATE`: `on`, `true`, `yes` or `1` (the default
in Landlock builds), and `off`, `false`, `no` or `0`. An empty value counts as unset, as it does for
those other switches. Three lists hold the grants:

| Variable | Directory grant | Individual file grant |
| --- | --- | --- |
| `UDA_LANDLOCK_READONLY_PATHS` | Read files and list directories beneath the path | Read the file |
| `UDA_LANDLOCK_READWRITE_PATHS` | Read, write, truncate, create, remove, link and rename beneath the path | Read, write and truncate the existing file |
| `UDA_LANDLOCK_EXECUTE_PATHS` | Read, list and execute beneath the path | Read and execute the file |

**Read and read/write grants do not imply execution.** An executable must be granted
execution explicitly. Execute grants do not grant write permission. Permissions are
additive: a writable subdirectory inside a read-only tree is writable, and a path
listed as both read/write and executable receives both grants. A narrower read-only
entry cannot revoke permission granted by a writable ancestor.

Lists use `:` separators and require absolute paths. Paths must already exist when
the server starts; create scratch directories before launching it. Spaces in paths
are supported when the environment variable is quoted, but `:` in a filename cannot
be represented. Relative paths are rejected. Empty entries such as the leading one in
`:/data` grant nothing and are ignored, so appending with `+=":/data"` is safe even when
the list starts out empty. Symlinks in configured paths resolve to their targets; access checks
follow filesystem objects, rather than trusting a textual path prefix. Directory
grants include descendants. A file grant does not permit access to sibling files or
allow creation, deletion or renaming through its parent directory.

**An unset or empty list grants nothing.** With no grants at all, every new open of
a handled kind is denied and the server cannot even read its plugin configuration,
so a Landlock build needs a policy to serve requests. `UDA_LANDLOCK=OFF` disables
enforcement and ignores the lists; the server logs a warning when it does. An empty
`UDA_LANDLOCK` is the same as none: the build default applies, or enforcement when any of
the path lists is set to a non-empty value. Any other value of `UDA_LANDLOCK` (a typo, for example) stops the
server from starting, rather than risking running unconfined.

A build without Landlock support does not enforce by default. Setting
`UDA_LANDLOCK=ON`, or any of the path lists set to a non-empty value (an empty list is the same
as none), requests a policy it cannot apply, so
the server refuses to start rather than running unconfined.

When the policy cannot be parsed or applied, the server exits before it can send
an error to the client, so the client reports only a closed connection or protocol
error. The cause is written to the server's stderr, which the supplied
`udaserver.sh` sends to `server.log` in the log directory (`etc` of the install with the default `LEGACY` layout, normally `/var/log/uda` with `SYSTEM`), and to `Error.log` when `UDA_LOG_LEVEL`
enables logging.

**Landlock does not replace `UDA_DOWNLOADABLE_PATHS`.** The two lists answer different
questions. The Landlock policy limits what the server process can open, and the server
must be able to read its own configuration, TLS certificate and private key, plugin
libraries and system files. `UDA_DOWNLOADABLE_PATHS` (formerly `UDA_ALLOWED_PATHS`;
also `:`-separated; the legacy name keeps `;`) limits which files clients can ask plugins such as `bytes` to
return. Without it, a client could download any file the server can read, including
its private key. Keep it to data directories; see
[server installation]({{ '/server_installation' | relative_url }}). The `bytes` plugin applies the list to
the file it actually opened, not the name it was given, so swapping in a symbolic link
mid-request cannot redirect a download. Landlock is a second layer, enforced by the kernel
on every open, including for plugins that do their own file I/O.
