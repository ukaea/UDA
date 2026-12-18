---
layout: default
title: UDA
nav_order: 1
---

# UDA 

UDA (Universal Data Access) is a client-server infrastructure designed to enable
the reading and passing of heterogeneous data format back to a client in a
universal data format.

## Architecture

The [C4 architecture explorer]({{ '/architecture/' | relative_url }}) shows the
client-server and fat-client forms, including deployment, request paths, and
the native plugin interface. The thin client connects to a remote server over TCP.
The fat client runs plugins inside the calling application.

UDA supports TLS with client certificates and OIDC bearer tokens; see
[Authentication]({{ '/authentication' | relative_url }}).

### Server

The shipped socket-activated deployment starts a UDA server process on demand
for each accepted client connection. The process serves that connection until
it closes or the server times out.

### Plugins

The server (or fat-client) dynamically loads a set of plugin libraries during
initialisation. These plugins define the functionality available to server to
handle data access requests.

### Client

The client is responsible for passing the user data request to a remote server
and making the returned data available.

### Fat-client

The fat-client is a combination of the client and server code and handles the
data access request using locally available plugins instead of passing the request
to a remote server.

## Installing

The quickest way to start is the Python client:

```sh
# Ubuntu: sudo apt install python3-venv python3-pip
python3 -m venv venv && source venv/bin/activate
python -m pip install pyuda
```

- [Client installation]({{ '/client_installation' | relative_url }}): pip, building the C and C++ client on Linux,
  macOS and Windows, containers, and using an installed client from your own code.
- [Server installation]({{ '/server_installation' | relative_url }}): the Ubuntu and Rocky/RHEL packages, building
  from source, running and configuring a server.

## Development

- [Creating a UDA plugin]({{ '/creating_plugins' | relative_url }}): add new data access functionality.
- [UDA development]({{ '/development' | relative_url }}): work on the UDA code itself.
