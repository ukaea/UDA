# 1. Model the production runtime boundaries

Date: 2026-10-07

## Status

Accepted

## Context

Production UDA has two runtime forms. A thin client communicates with a remote server.
A fat client performs server-side processing and plugin dispatch in the caller's process.
The builds share protocol, cache, logging, structure, and plugin code.

## Decision

Model the Thin Client Library and UDA Server as the participants in the network exchange.
Model the Fat Client Library as a separate container because it has an embedded deployment
boundary, even though it links many of the same object libraries.

## Consequences

Container and deployment diagrams show the two ways to use UDA. The code map identifies
the production build targets and the shared source behind the runtime responsibilities.
