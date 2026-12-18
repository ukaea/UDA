---
layout: default
title: Server Installation
has_children: true
nav_order: 2
---

# UDA server installation
{:.no_toc}

The UDA server runs on Linux and macOS. It does not run on Windows: only the [client]({{ '/client_installation' | relative_url }}) is supported there.

## Quick start

On Ubuntu 24.04, or Rocky Linux 8 and RHEL 8, install the package from the
[releases page](https://github.com/ukaea/UDA/releases) and start the listener:

```sh
# Ubuntu 24.04
sudo apt install ./uda_*.deb

# Rocky Linux 8 (RHEL 8: see the package page)
sudo dnf install epel-release
sudo dnf install ./uda-*.rpm

sudo systemctl start uda.socket
sudo systemctl enable uda.socket
uda_cli --request "help::help()"
```

If the last command prints the list of `HELP` plugin functions, the server is working. For any other
platform, build from source.

## Pick a route

| You want to | Go to |
|---|---|
| Install a ready-made server on Ubuntu 24.04 or Rocky/RHEL 8 | [Linux packages]({{ '/server_installation/packages' | relative_url }}) |
| Build the server from source (Linux, macOS) | [Build from source]({{ '/server_installation/build' | relative_url }}) |
| Look up a CMake option | [Build options]({{ '/server_installation/build-options' | relative_url }}) |
| Start the server with systemd, xinetd or launchd | [Run the server]({{ '/server_installation/running' | relative_url }}) |
| Set log levels, plugin registration, downloadable paths, TLS | [Configure the server]({{ '/server_installation/configuration' | relative_url }}) |
| Understand cancelled requests and exit status 151 | [Aborted sessions]({{ '/server_installation/aborted-sessions' | relative_url }}) |
| Restrict what the server process can open | [Server sandboxing]({{ '/server_sandboxing' | relative_url }}) |
| Enable TLS or OIDC | [Authentication]({{ '/authentication' | relative_url }}) |

## How the server runs

A super-server daemon (systemd, xinetd or launchd) listens on the port, 56565 by default, and starts a new
`uda_server` process for each client connection. The process runs until the client disconnects or the
server times out. Each process is started by a script, `udaserver.sh`, that reads the configuration and then
runs `uda_server`, so configuration changes apply to the next connection without restarting anything.

## Where each old section went
{:.no_toc}

Sections of the previous single page, for old links and bookmarks.

| Old section | Now |
|---|---|
| <span id="prerequisites"></span>Prerequisites | [server_installation/build#requirements]({{ '/server_installation/build#requirements' | relative_url }}) |
| <span id="supported-oss"></span>Supported OSs | [#how-the-server-runs](#how-the-server-runs) |
| <span id="installing-the-linux-packages"></span>Installing the Linux packages | [server_installation/packages]({{ '/server_installation/packages' | relative_url }}) |
| <span id="rocky-linux-8"></span>Rocky Linux 8 | [server_installation/packages#rocky-linux-8]({{ '/server_installation/packages#rocky-linux-8' | relative_url }}) |
| <span id="rhel-8-untested"></span>RHEL 8 (untested) | [server_installation/packages#rhel-8-untested]({{ '/server_installation/packages#rhel-8-untested' | relative_url }}) |
| <span id="ubuntu-2404"></span>Ubuntu 24.04 | [server_installation/packages#ubuntu-2404]({{ '/server_installation/packages#ubuntu-2404' | relative_url }}) |
| <span id="what-the-packages-install"></span>What the packages install | [server_installation/packages#what-the-packages-install]({{ '/server_installation/packages#what-the-packages-install' | relative_url }}) |
| <span id="supported-distributions"></span>Supported distributions | [server_installation/packages#supported-distributions]({{ '/server_installation/packages#supported-distributions' | relative_url }}) |
| <span id="building-uda"></span>Building UDA | [server_installation/build]({{ '/server_installation/build' | relative_url }}) |
| <span id="running-the-server"></span>Running the server | [server_installation/running]({{ '/server_installation/running' | relative_url }}) |
| <span id="systemd"></span>systemd | [server_installation/running#systemd]({{ '/server_installation/running#systemd' | relative_url }}) |
| <span id="xinetd"></span>xinetd | [server_installation/running#xinetd]({{ '/server_installation/running#xinetd' | relative_url }}) |
| <span id="launchd"></span>launchd | [server_installation/running#launchd-macos]({{ '/server_installation/running#launchd-macos' | relative_url }}) |
| <span id="aborted-sessions"></span>Aborted sessions | [server_installation/aborted-sessions]({{ '/server_installation/aborted-sessions' | relative_url }}) |
| <span id="server-configuration-and-logging"></span>Server configuration and logging | [server_installation/configuration]({{ '/server_installation/configuration' | relative_url }}) |
| <span id="machine-specific-configurations"></span>Machine-specific configurations | [server_installation/configuration#machine-specific-configuration]({{ '/server_installation/configuration#machine-specific-configuration' | relative_url }}) |
| <span id="general-server-specific-options"></span>General server-specific options | [server_installation/configuration#general-options]({{ '/server_installation/configuration#general-options' | relative_url }}) |
| <span id="uda_plugin_fail_on_load"></span>UDA_PLUGIN_FAIL_ON_LOAD | [server_installation/configuration#uda_plugin_fail_on_load]({{ '/server_installation/configuration#uda_plugin_fail_on_load' | relative_url }}) |
| <span id="uda_downloadable_paths"></span>UDA_DOWNLOADABLE_PATHS | [server_installation/configuration#uda_downloadable_paths]({{ '/server_installation/configuration#uda_downloadable_paths' | relative_url }}) |
| <span id="linux-filesystem-restrictions-with-landlock"></span>Linux filesystem restrictions with Landlock | [server_installation/configuration#linux-filesystem-restrictions-with-landlock]({{ '/server_installation/configuration#linux-filesystem-restrictions-with-landlock' | relative_url }}) |
| <span id="plugin-specific-options"></span>Plugin-specific options | [server_installation/configuration#plugin-specific-options]({{ '/server_installation/configuration#plugin-specific-options' | relative_url }}) |
| <span id="configuring-a-server-to-accept-authenticated-connections-only"></span>Configuring a server to accept authenticated connections only | [server_installation/configuration#accepting-authenticated-connections-only]({{ '/server_installation/configuration#accepting-authenticated-connections-only' | relative_url }}) |
| <span id="contents"></span>Contents | (the page itself) |
