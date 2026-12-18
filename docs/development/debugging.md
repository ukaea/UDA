---
layout: default
title: Debug the server
parent: UDA Development
nav_order: 3
---

# Debug the server
{:.no_toc}

Debugging the client, or a fat client, is ordinary debugging: build with `-DCMAKE_BUILD_TYPE=Debug` and use
`gdb` or `lldb`. The server is harder, because the super-server daemon starts a `uda_server` process only when a
client connects, and the process lives only as long as the connection. You therefore need two debugger sessions: a client
that pauses after the connection is made, and a second debugger that attaches to the server process.

Start from a Debug build with a [development server]({{ '/development/dev-server' | relative_url }}) running. The
commands below use `gdb`.

## 1. Pause the client

Run `uda_cli` under `gdb` and stop it once it has sent its first message to the server. Breaking on
`xdrrec_endofrecord`, the call that ends each message the client sends, does that. The `help::help()` request
below is a placeholder for the request you are investigating.

```sh
gdb --args uda_cli -h localhost -p 56565 "help::help()"
```

```
(gdb) set breakpoint pending on
(gdb) break xdrrec_endofrecord
(gdb) run
```

When the breakpoint hits, `bt` shows `idamClient` in `source/client/udaClient.cpp` as the caller. By now the
server process exists and is waiting for the client.

## 2. Attach to the server

In another terminal, find the server's process ID. The process is named `uda_server`.

```sh
# all uda_server process IDs; enough if only one client is connected
pidof uda_server

# start times and binary locations, to tell several apart
ps -fe | grep uda_server
```

Attach, set a breakpoint in the plugin or server code you are interested in, and continue. This example stops in
the `HELP` plugin:

```sh
gdb -p <PID>
```

```
(gdb) break helpPlugin
(gdb) continue
```

A plugin function can be entered more than once per connection: for example `helpPlugin` is also called to reset
the plugins. Use `bt` to see which call you are in.

## 3. Release the client

In the client's `gdb`, type `continue`. The client carries on and waits for the server, which you can now step
through. Detach the server's debugger (`detach`) when you have finished, or the server stays stopped.
