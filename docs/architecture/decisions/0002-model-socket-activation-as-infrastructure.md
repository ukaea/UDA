# 2. Model socket activation as deployment infrastructure

Date: 2026-10-07

## Status

Accepted

## Context

A production UDA server does not normally own its listening socket. A systemd socket unit,
xinetd service, or launchd socket accepts connections and launches `udaserver.sh`. The
script loads site configuration and starts a UDA server process with the accepted socket.
There can therefore be many concurrent server processes, but each process serves one
client connection and ends when that connection closes or times out.

Treating the listener as a UDA container would imply that it is application code built and
released by UDA. Showing only a long-running UDA Server instance would hide the operational
concurrency and lifecycle model.

## Decision

Represent the socket-activation service and `udaserver.sh` launcher as infrastructure
nodes. Represent the launched server as a nested deployment node
with `0..N` instances and place the UDA Server and Plugin Libraries container instances
inside it.

The deployment view follows acceptance and transfer of the socket through the listener
and launcher. The logical client-to-server XDR exchange remains in the container model
and dynamic views.

## Consequences

The deployment diagram now communicates the process-per-connection lifecycle and the
operating-system dependency. It intentionally abstracts over the three supported service
managers because they implement the same architectural role. Service-manager-specific
limits and configuration remain in the operational documentation and configuration files.
