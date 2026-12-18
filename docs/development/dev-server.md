---
layout: default
title: Run a development server
parent: UDA Development
nav_order: 1
---

# Run a development server
{:.no_toc}

A build installed with the default `LEGACY` layout includes `rc.uda`, a script that runs xinetd as you, with
the configuration in the install prefix, listening on the port in `etc/xinetd.conf`. It needs no root access and
is for development and testing only. For a real deployment use [systemd, xinetd or launchd]({{ '/server_installation/running' | relative_url }}).
It needs xinetd (`sudo apt install xinetd` on Ubuntu) to be installed *before* you configure the build: CMake writes
xinetd's path into the script. Without it the script fails with `XINETD_EXE-NOTFOUND: command not found`: install
xinetd and configure again.

```sh
cd <install-prefix>/etc
./rc.uda start
./rc.uda status         # prints "rc.uda: server running"
```

Check it with the command-line client, which is in `<install-prefix>/bin`:

```sh
export PATH="<install-prefix>/bin:$PATH"
uda_cli -h localhost -p 56565 "help::help()"
```

The reply starts with the list of `HELP` plugin functions:

```
request: help::help()

Help	List of HELP plugin functions:

services()		Returns a list of available services with descriptions
ping()			Return the Local Server Time in seconds and microseconds
servertime()		Return the Local Server Time in seconds and microseconds
servermetadata()	Return the server's compiled-in capabilities and version
```

To stop the server:

```sh
./rc.uda stop
```

## Where things are

- `rc.uda` takes `start`, `stop` and `status`. If the server is not running, `status` prints
  `rc.uda: <rundir>/xinetd.<hostname>.pid not found, server not running`, where `<rundir>` is `<prefix>/etc` in the
  default layout.
- xinetd runs the server as the user who configured the build (`UDA_SERVICE_USER` overrides this). If `$USER` is
  unset when you configure (in a container or CI job, for example), pass `-DUDA_SERVICE_USER=<user>`: otherwise
  `xinetd.conf` has an empty `user =` and xinetd disables the service.
- xinetd's own log is `etc/mylog.<hostname>`, and the server writes `etc/server.log` and `etc/startup.log`.
- The port is set when you configure the build (`-DUDA_SERVER_PORT=`) and appears in `etc/xinetd.conf`. Two
  servers on the same host need different ports; use `-p <port>` with `uda_cli` for a non-default one.

## Check the socket alone

`nc -zv -4 localhost 56565` reports whether the port accepts connections.

## macOS

`rc.uda` runs xinetd. Without xinetd, for example on macOS, run the server under
[launchd]({{ '/server_installation/running#launchd-macos' | relative_url }}).
