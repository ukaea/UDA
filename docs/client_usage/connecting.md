---
layout: default
title: Connecting
nav_order: 1
parent: Using the UDA client
---

# Connecting to a server
{:.no_toc}

```sh
export UDA_HOST=uda.example.org
export UDA_PORT=56565
```

The client connects when the first request is made, and keeps that connection for later requests
until the server's [timeout](#server-lifetime) passes or the client closes it.

## Host and port

| Where | Host | Port |
|:------|:-----|:-----|
| Environment | `UDA_HOST` | `UDA_PORT` (56565 if unset) |
| C | `putIdamServerHost(host)`, `putIdamServer(host, port)` | `putIdamServerPort(port)`, `putIdamServer(host, port)` |
| C, for one request | `idamGetAPIWithHost(signal, source, host, port)` | |
| C++ | `uda::Client::setServerHostName(host)` | `uda::Client::setServerPort(port)` |
| Python | `pyuda.Client.server = host` | `pyuda.Client.port = port` |
| `uda_cli` | `-h`, `--host` | `-p`, `--port` (defaults `localhost` and 56565 always override the environment: pass `--host` and `--port`) |

A value set through the API takes precedence over the environment. Read the current values back with
`getIdamServerHost()` and `getIdamServerPort()` (C), `Client::serverHostName()` and
`Client::serverPort()` (C++), or the same attributes in Python. The API settings are per process,
not per client object.

Set the server before the first request. Changing it later makes the next request open a new
connection (`putIdamServerHost` sets `server_reconnect`).

To use TLS for one server, write its name with the prefix `SSL://`, or give it an entry in the
host list. This holds for every connection to that server until a host is set again. A host set
without the prefix is connected to without TLS, unless `UDA_CLIENT_TLS_MODE` or the host list asks
for it. Once the client has tried to connect, the accessors return the name without the prefix: to
return to a server later, set the name you set before, not the one read back.

A client that cannot connect retries: it waits a random time of up to `UDA_MAX_SOCKET_DELAY` seconds
(default 10) and tries again, up to `UDA_MAX_SOCKET_ATTEMPTS` more times (default 3); with
`UDA_MAX_SOCKET_DELAY=0` it does not wait. If it then still cannot connect, and `UDA_HOST2` is set and
different from `UDA_HOST`, it tries that host, on `UDA_PORT2`. TLS is asked for separately for each of
the two: with `SSL://` on `UDA_HOST` only, the connection to the second host does not use TLS. A request to an address where nothing
is listening therefore takes a while to fail.

## Server lifetime

A server process is started for each client connection and stays alive for 600 seconds by default,
measured from its start; after that the next request
starts a new one. `UDA_TIMEOUT` (seconds) changes the default for a client, and the `TIMEOUT` and
`IDLE_TIMEOUT` [client options]({{ '/client_usage/options/#timeout' | relative_url }}) change it from code.

## Environment variables

| Variable | Meaning | Default |
|:---------|:--------|:--------|
| `UDA_HOST`, `UDA_PORT` | the server | none, 56565 |
| `UDA_HOST2`, `UDA_PORT2` | a second server to try if the first cannot be reached | none |
| `UDA_TIMEOUT` | server lifetime in seconds | 600 |
| `UDA_MAX_SOCKET_DELAY`, `UDA_MAX_SOCKET_ATTEMPTS` | connection retry delay and attempts | 10, 3 |
| `UDA_LOG` | directory for client log files | `./` |
| `UDA_LOG_LEVEL` | `ACCESS`, `ERROR`, `WARN`, `INFO` or `DEBUG` | logging off |
| `UDA_LOG_MODE` | `a` to append to the log files | they are overwritten |
| `UDA_API_DELIM` | the delimiter between plugin and function in a request | `::` |
| `UDA_DEVICE`, `UDA_ARCHIVE`, `UDA_FILE_FORMAT` | defaults used when parsing a request | none |
| `UDA_ALTRANK` | read at startup, but has no effect in 2.10: the client resets the alt-rank option before every request. See [Client options]({{ '/client_usage/options/' | relative_url }}) | 0 |
| `UDA_AUTH_TOKEN`, `UDA_CLIENT_TLS_*` | TLS and authentication: see [Authentication]({{ '/authentication/' | relative_url }}) | |

## Authentication

The client authenticates to servers that require it with TLS certificates or a bearer token, set up
through environment variables before the first request. See [Authentication]({{ '/authentication/' | relative_url }}).
