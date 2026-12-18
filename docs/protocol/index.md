---
layout: default
title: Wire protocol
nav_order: 10
has_children: true
---

# Wire protocol

How a UDA client and server talk. UDA 2.10 speaks **protocol version 11** (`UDA_PROTOCOL_VERSION` in
`source/clientserver/udaDefines.h`); both sides use the lower of the two peers' versions, so mixed versions interoperate
(2.9.3 speaks protocol 10); the differences are described on the pages below.

| Page | Contents |
|---|---|
| [Protocol 11 wire layout]({{ '/protocol/protocol-11/' | relative_url }}) | version negotiation, `CLIENT_BLOCK` and `SERVER_BLOCK` field order, client flags, the get-batch reply layout |
| [Dimension compression models]({{ '/protocol/dimension-compression/' | relative_url }}) | how a regular dimension is sent as a model, the five methods, and the exact arithmetic a decoder must use |

These pages are the authoritative description for people writing a client, a server or a test against the wire
format. Application and plugin authors do not need them: see [Using the UDA client]({{ '/client_usage/' | relative_url }}) and
[Creating a UDA plugin]({{ '/creating_plugins/' | relative_url }}).
