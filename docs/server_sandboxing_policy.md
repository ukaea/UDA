---
layout: default
title: Starter and hand-written policy
parent: Server sandboxing
grand_parent: Server Installation
nav_order: 2
---

# The starter policy and writing a policy by hand
{:.no_toc}

## The shipped starter policy

In a Landlock build, the installed `etc/udaserver.cfg` sets an active starter policy
when the server launches. It grants read access to the install's `etc` directory,
every directory in `LD_LIBRARY_PATH`, the system library directories, the loader
cache and configuration, time zone data, the name-resolution files, the system trust stores (`/etc/ssl`, `/etc/pki`,
`/usr/share/ca-certificates`, `/usr/local/share/ca-certificates`, `/etc/ca-certificates` and
`/var/lib/ca-certificates`) and `/dev/urandom`. Landlock judges the path a symbolic link resolves to, and
`/etc/ssl/certs` links into another tree on most distributions (for example `/etc/pki` on RHEL and Rocky), so the
trust store a server's TLS and OIDC requests use must be listed, not just `/etc/ssl`. It grants read/write access to a scratch directory,
`etc/scratch` (created with mode 700, and used for `UDA_PLUGIN_REDIRECT_DIR` and
`UDA_WORK_DIR`), and to `/dev/null`. It grants execute access to `/bin/sh`, `head`,
the programs named by `UDA_DUMP_NETCDF` and `UDA_DUMP_IDA`, and the ELF loaders in
`/lib64` and `/lib`. Entries missing on the host are left out, so the same file works
across distributions.

The paths above are for the default `LEGACY` install layout. With
`-DUDA_INSTALL_LAYOUT=SYSTEM`, the policy grants the configuration directory
(`/etc/uda`) instead of the install's `etc`, the scratch directory is
`<runstatedir>/uda/scratch` (`/var/run/uda/scratch` by default; the server user must be
able to create it, e.g. via systemd's `RuntimeDirectory=uda`), and `udaserver.sh` writes
`server.log` to the log directory (normally `/var/log/uda`).

The starter policy does not grant access to data. Append your data directories, and
anything your plugins read, write or run, in a file sourced after `udaserver.cfg`,
such as `etc/machine.d/<host>.cfg` or `etc/plugins.d/*.cfg`:

```sh
UDA_LANDLOCK_READONLY_PATHS+=":/srv/uda/data"
```

The same applies to authentication files kept outside the configuration directory: the
TLS certificate, key, CA and CRL files, the identity-provider file named by
`UDA_SERVER_AUTH_CONFIG`, and the CA bundle for contacting an identity provider
(`UDA_SERVER_OIDC_CA_BUNDLE`, or a provider's `ca_bundle` in the OIDC TOML). The server reads
them after the policy is enforced, and a file it cannot read fails closed: the TLS handshake or every
bearer token is refused. A missing grant for the OIDC CA bundle is not caught at start-up: the
server starts, and every fetch from the identity provider then fails with error 702 or 703. See
[authentication]({{ '/authentication' | relative_url }}).

## Writing a policy by hand

For a server launched some other way, set the lists directly. For example, after
creating `/var/tmp/uda`, configure a read-only data tree, runtime files, writable
scratch space and the programs the server runs itself (shown for x86-64):

```sh
export UDA_LANDLOCK_READONLY_PATHS="$UDA_ROOT/etc:$UDA_ROOT/lib:/srv/uda/data:/usr/lib:/usr/lib64:/lib:/lib64:/etc/ld.so.cache"
export UDA_LANDLOCK_READWRITE_PATHS="/var/tmp/uda:/dev/null"
export UDA_PLUGIN_REDIRECT_DIR="/var/tmp/uda"
export UDA_WORK_DIR="/var/tmp/uda"
export UDA_LANDLOCK_EXECUTE_PATHS="/bin/sh:/usr/bin/head:/lib64/ld-linux-x86-64.so.2"
```

Every listed path must exist, so remove entries your distribution does not have
(for example `/usr/lib64` or `/lib64` on some Debian-based systems). The library
directories must cover wherever plugin dependencies are installed, including
multiarch directories such as `/usr/lib/x86_64-linux-gnu` and `lib64` directories on
RHEL-like systems. Without read access to `/etc/ld.so.cache`, the dynamic loader
only searches its default trusted directories and `LD_LIBRARY_PATH`.

**The server runs external programs even without plugins that do.** To detect the
format of a requested file that has no extension, it runs `head -c10 <file>`
through `/bin/sh` with `popen()`. It then runs the program named by `UDA_DUMP_NETCDF`
(for HDF-labelled files) or `UDA_DUMP_IDA` (for other files), if that variable is set. Grant
execute permission to `/bin/sh`, `head`, any configured dump programs and the ELF
interpreter they use. The command discards errors with `2>/dev/null`, so `/dev/null`
also needs a read/write grant. Without these grants, requests for files without
extensions fail with "Unable to Identify the File's Format" (system error 13, EACCES).

`UDA_PLUGIN_REDIRECT_DIR` directs plugin output capture to the permitted scratch
directory; without it, that capture uses `/tmp`, which would need its own writable
grant. `UDA_WORK_DIR` likewise holds the temporary XDR files used for structured
data in server-to-server requests; it also defaults to `/tmp`. Adapt the runtime
paths to your deployment; include plugin configuration, plugin libraries and their
dependencies, certificates, and any other required reads.
Libraries loaded with `dlopen()` need read access, not Landlock execute permission.
When launching an external program, grant its path execute permission **and** grant
the ELF interpreter (dynamic loader) or script interpreter execute permission. Its
libraries and other inputs also need read access. For example, an AArch64 deployment
may need `/lib/ld-linux-aarch64.so.1`; determine the loader for the actual executable
rather than copying a path for a different architecture.
