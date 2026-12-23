---
layout: default
title: Linux packages
parent: Server Installation
nav_order: 2
---

# Install the Linux packages
{:.no_toc}

UDA is distributed as a single binary package: an `.rpm` for Rocky Linux 8 and RHEL 8, and a `.deb` for
Ubuntu 24.04. Each package holds everything: the server, the client and its command-line tool, the libraries
and headers, the bundled plugins, and the configuration files. There are no separate component packages.

Download the package for your distribution from the
[releases page](https://github.com/ukaea/UDA/releases) (the release workflow attaches the `.deb`, `.rpm` and a
`.tar.gz` of each distribution to the release), or [build it yourself](#build-the-packages-yourself).

## Contents
{:.no_toc}
1. TOC
{:toc}

## Rocky Linux 8

The package needs Cap'n Proto and fmt libraries that only EPEL provides, so enable EPEL first. Without it, `dnf`
reports that nothing provides `libcapnp.so.0.7.1`, `libfmt.so.6` or `pkgconfig(fmt)`.

```sh
sudo dnf install epel-release
sudo dnf install ./uda-*.rpm
```

## RHEL 8 (untested)

RHEL does not ship `epel-release` itself. Install it from the EPEL site, then the package:

```sh
sudo dnf install https://dl.fedoraproject.org/pub/epel/epel-release-latest-8.noarch.rpm
sudo dnf install ./uda-*.rpm
```

Some EPEL packages also need the CodeReady Builder repository; enable it if `dnf` still reports missing dependencies.

## Ubuntu 24.04

```sh
sudo apt install ./uda_*.deb
```

`apt` installs the system libraries the package depends on.

## Start the server

Installing the package does not start a listener. Start and enable the systemd socket, then check it
with the client:

```sh
sudo systemctl start uda.socket
sudo systemctl enable uda.socket
uda_cli --request "help::help()"
```

Other listeners, and what to edit under `/etc/uda`, are in [Run the server]({{ '/server_installation/running' | relative_url }})
and [Configure the server]({{ '/server_installation/configuration' | relative_url }}).

## What the packages install

The paths are those of a package built with the `SYSTEM` layout and prefix `/usr`:

| Path | Contents |
|:-----|:---------|
| `/usr/bin` | `uda_server`, `uda_cli`, `install_plugin` |
| `/usr/lib64` (RPM), `/usr/lib/<multiarch>` (DEB) | the UDA libraries; plugins under `uda/plugins` |
| `/usr/include/uda` | headers |
| `/etc/uda` | `udaserver.cfg`, `xinetd.conf`, `udagenstruct.conf`, `README.md`, `launchd.udaserver.plist` (unused on Linux), `machine.d/`, the plugin registry `plugins/udaPlugins.conf`, `plugins/udaPlugins.test.conf` (the same plus the test plugins) and one `udaPlugins_<NAME>.conf` per bundled plugin, `plugins.d/` |
| `/usr/libexec/uda` | `udaserver.sh`, the script that each connection runs, and `rc.uda` |
| `/usr/lib/systemd/system` | `uda.socket` (port 56565) and `uda@.service` |
| `/usr/lib/sysusers.d/uda.conf` | creates the `uda` service user and group |
| `/usr/lib/tmpfiles.d/uda.conf` | creates `/var/log/uda` and `/run/uda` |

- **Service user.** The package creates a `uda` system user and group (through `systemd-sysusers`, which needs
  systemd) when it is installed, and leaves them in place when the package is removed. The units and the xinetd file
  run the server as `uda`. A source build uses `UDA_SERVICE_USER` to run as an existing user instead; the package then
  creates no user.
- **Service units.** Installing the package does not enable or start a listener. To use systemd or xinetd, follow
  [Run the server]({{ '/server_installation/running' | relative_url }}): the unit files are already in `/usr/lib/systemd/system`, and the xinetd
  file is `/etc/uda/xinetd.conf`. Edit a copy of a unit in `/etc/systemd/system` rather than the file in
  `/usr/lib/systemd/system`, which the next package upgrade replaces.
- **Log and runtime directories.** The package creates `/var/log/uda` and `/run/uda` (the server's `/var/run/uda`),
  owned by `uda:uda`, on installation and again at each boot, through `systemd-tmpfiles`. If you installed a
  pre-release package, these may still belong to root: run `chown -R uda: /var/log/uda /run/uda` once.
- **Configuration files.** Everything under `/etc/uda` is a configuration file of the package, so an upgrade does not
  discard your edits:
  - `.rpm` (`%config(noreplace)`): an upgrade keeps a changed file and writes the new version beside it as
    `<file>.rpmnew`. On removal, a changed file is kept as `<file>.rpmsave`.
  - `.deb`: an upgrade asks before replacing a changed file (with `--force-confold` it keeps yours and writes the new
    one as `<file>.dpkg-dist`). `apt remove` leaves the files in place; `apt purge` deletes them.
- **TLS keys.** The server reads its certificate and private key as `uda`. Make the key `root:uda` with mode `0640`,
  in a directory that is `root:uda` and `0750`; see [Deploying UDA with TLS and OIDC
  authentication]({{ '/authentication-deployment' | relative_url }}). A key readable only by root makes every TLS connection fail.
- **Test plugins.** `TESTPLUGIN`, `LEGACYTEST` and `TEMPLATEPLUGIN` are installed, but `/etc/uda/plugins/udaPlugins.conf`
  does not register them, so a default server does not run them. To test the basic functionality of a server, either
  point `UDA_PLUGIN_CONFIG` at `/etc/uda/plugins/udaPlugins.test.conf` (the default registry plus the test plugins; set
  it in `/etc/uda/machine.d/<host>.cfg` or `udaserver.cfg`), or register one with `install_plugin install TESTPLUGIN`
  and remove it again with `install_plugin uninstall TESTPLUGIN`. On a site that has added its own plugins prefer
  `install_plugin`: `udaPlugins.test.conf` is a snapshot of the default registry, so pointing `UDA_PLUGIN_CONFIG` at it
  leaves out the site's own plugins.
- **Upgrading a kept `udaPlugins.conf`.** A `udaPlugins.conf` you edited is kept on upgrade (the new one is written as
  `udaPlugins.conf.rpmnew`, or offered as `.dpkg-dist`), and it keeps its old lines. Merge the new file in: the test
  plugins are no longer registered by default (remove their entries), and the registration of other bundled plugins
  changed. The sixth field (index 5, the interface version) of `HELP`, `BYTES` and `UDA` is now 2, and a line left at the old
  value registers the plugin as a version 1 plugin.

## Supported distributions

The `.rpm` is install-tested on Rocky Linux 8 (arm64) and the `.deb` on Ubuntu 24.04 (arm64); x86_64 packages are
built but not yet install-tested (RHEL 8 is expected to match Rocky 8 but
has not been tested). The packages are built without Landlock; for trust store access under Landlock in a source
build (`ENABLE_LANDLOCK=ON`), see [Identity provider over
HTTPS]({{ '/authentication-deployment#identity-provider-over-https' | relative_url }}).

## Build the packages yourself

`docker/Dockerfile.ubuntu24.04` and `docker/Dockerfile.rocky8` build the `.deb` and `.rpm` from a checkout, the
same way the release workflow does. See [Docker]({{ '/client_installation/docker' | relative_url }}).

Building the `.deb` needs CMake 3.20 or later. With an older CMake the configure step only prints a status message
saying so, and the `.deb` build then stops in CPack with "cannot find library libuda_*"; the tarball and the `.rpm`
do not need 3.20.
