---
layout: default
title: Run the server
parent: Server Installation
nav_order: 5
---

# Run the server
{:.no_toc}

The server is started by a super-server daemon, one `uda_server` process per client connection. Use systemd on
Linux, xinetd on Linux if you prefer it, and launchd on macOS. All three run the script `udaserver.sh`, which
loads the configuration (`udaserver.cfg`) and then starts `uda_server`.

## Contents
{:.no_toc}
1. TOC
{:toc}

Where the files are depends on how UDA was installed. In the commands below, `<etc>` is the `etc` directory of
a source build's prefix (for example `/usr/local/etc`), and the Linux packages put the same files in
`/etc/uda` and `/usr/lib/systemd/system` (see [Linux packages]({{ '/server_installation/packages' | relative_url }})).

## systemd

Copy the two unit files, then start and enable the socket:

```sh
sudo cp <etc>/uda.socket <etc>/uda@.service /etc/systemd/system
sudo systemctl start uda.socket
sudo systemctl enable uda.socket
```

With the packages the unit files are already installed: run the last two commands only. Set the port in the
`ListenStream` line of `uda.socket`, and the connection limits in the same file (`MaxConnections`,
`MaxConnectionsPerSource`). The path of the script that starts a server is in `uda@.service`.

There is one `uda@` instance per connection. Failed ones, such as refused clients, are removed as soon as they end
(`CollectMode=inactive-or-failed`, systemd 236 or later), so look for them in the journal, `journalctl -u 'uda@*'`, and not
in `systemctl --failed`.

## xinetd

Copy `<etc>/xinetd.conf` into `/etc/xinetd.d`, renaming it, and start xinetd:

```sh
sudo cp <etc>/xinetd.conf /etc/xinetd.d/uda
sudo systemctl start xinetd
sudo systemctl enable xinetd
```

The port and the connection limits (`instances`, `per_source`) are in that file. To run a throwaway xinetd
server as an ordinary user, without installing anything into `/etc`, see
[Run a development server]({{ '/development/dev-server' | relative_url }}).

## launchd (macOS)

The `SockServiceName` key in `launchd.udaserver.plist` sets the port (56565 by default). Copy the file into
the LaunchAgents directory and load it:

```sh
cp <etc>/launchd.udaserver.plist ~/Library/LaunchAgents/.
launchctl load ~/Library/LaunchAgents/launchd.udaserver.plist
launchctl start udaserver
```

To stop it:

```sh
launchctl stop udaserver
launchctl unload ~/Library/LaunchAgents/launchd.udaserver.plist
```

## Check that it works

From the machine running the server:

```sh
uda_cli --request "help::help()"
```

A working server prints the list of functions of the `HELP` plugin. If the connection is refused, check that
the listener is running (`systemctl status uda.socket`) and that nothing else is using the port. To test
the socket alone, `nc -zv -4 localhost 56565` reports whether the port accepts connections.

A source build writes its logs next to the configuration, in `<etc>` (`server.log` and `startup.log`); the
packages write to `/var/log/uda`. See [Configure the server]({{ '/server_installation/configuration' | relative_url }}).
