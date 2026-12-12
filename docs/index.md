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

UDA supports SSL certificate based authentication.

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

Information about installing a UDA client (including the pyuda Python wrapper)
can be found [here](client_installation).

Information about installing and configuring a UDA server can be found
[here](server_installation).

## Development

Information about developing new plugin functionality can be found 
[here](creating_plugins).

Information about general development of the UDA code can be found
[here](development).
