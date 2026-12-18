---
layout: default
title: Protocol 11 wire layout
parent: Wire protocol
nav_order: 1
---

# UDA protocol 11 wire layout

Policy: the protocol version bumps once per release. 2.9.3 speaks protocol 10; every 2.10 wire
addition (authentication, lossless dimension compression, batch get) is protocol 11. There are no
per-feature protocol constants: a feature that needs "version 11" tests `protocolVersion >= 11`.

## Version negotiation

- The client's first message (CLIENT_BLOCK) is sent at the client's own version
  (`client_version`, `udaClient.cpp`), because the server version is not yet known. It carries
  `version` as its first field.
- The server replies with a SERVER_BLOCK carrying its own version. Both sides then use
  `min(client, server)` for the rest of the connection.
- `xdr_client` reads `version` from the stream and caps its own `protocolVersion` at it, so a
  decoder never reads fields the sender did not write. After the handshake both sides encode and
  decode at the negotiated minimum, so no unread tail exists mid-record. A request is one XDR
  record holding CLIENT_BLOCK + REQUEST_BLOCK + PUTDATA list back to back.
- The handshake CLIENT_BLOCK is the only record whose tail can be discarded: a v11 message decoded
  by a v10-capped decoder yields the v10 fields, and the unread tail is dropped by the next
  `xdrrec_skiprecord`. **Rule: any block that can leave an unread tail must be the last item in
  its record.** Covered by `test/unit_tests/clientserver/protocol_layout.test.cpp`.
- Consequence: new fields are only ever appended after all older fields, and gated by
  `protocolVersion >= N`. Never insert before an existing field.

## CLIENT_BLOCK field order (`xdr_client`, `xdrlib.cpp`)

| # | Field | Since | Notes |
|---|-------|-------|-------|
| 1 | `version` (int) | 1 | always read, sets the decode cap |
| 2 | `pid` (int) | 1 | |
| 3 | `timeout` (int) | 1 | |
| 4 | `uid` (string) | 1 | |
| 5 | `clientFlags` (u_int), `altRank` (int) | 6 | v<6: an int then altRank, flags forced to 0 |
| 6 | `get_nodimdata`, `get_datadble`, `get_timedble`, `get_dimdble`, `get_scalar`, `get_bytes`, `get_bad`, `get_meta`, `get_asis`, `get_uncal`, `get_notoff` (ints) | 1 | |
| 7 | `privateFlags` (u_int) | 5 | |
| 8 | `OSName`, `DOI` (strings) [`uid2` if SECURITYENABLED] | 7 | |
| 9 | `compressDim` (int) | 11 (present) | unconditional at v>=11. Absent below 11: receiver keeps the default (`COMPRESS_DIM`, compression on). Set to 0 by the `noDimCompression` property; the server then sends every dimension array uncompressed |
| 10 | AUTHENTICATION_BLOCK: `authentication_type`, `payload_length`, `payload` | 11 (present) | only if `clientFlags & CLIENTFLAG_AUTHENTICATE` |

The AUTHENTICATION_BLOCK may be present only in the first CLIENT_BLOCK of a connection, the handshake. A client
clears `CLIENTFLAG_AUTHENTICATE` on every later CLIENT_BLOCK, so no token bytes follow the handshake.

What a server does with the AUTHENTICATION_BLOCK payload: the block is always consumed from the stream, so the
layout never depends on server configuration. Only the handshake's CLIENT_BLOCK is decoded into memory, and only by a
server that verifies tokens (built with OIDC, `UDA_SERVER_AUTHENTICATION` set). Any other server reads the payload into
a scratch buffer and drops it, and a server that does verify drops the payload of every later CLIENT_BLOCK the same
way, silently. After the handshake the block handed to plugins is empty (`authentication_type` 0, no payload,
`CLIENTFLAG_AUTHENTICATE` cleared), so a plugin never sees the token.

Ordering rule: unconditional v11 fields go before the flag-conditional auth block. The auth block
is variable-presence, so anything placed after it would have a position that depends on a flag.
Any further 2.10 CLIENT_BLOCK field is appended between 9 and 10 (unconditional) in the same way.

Get-batch adds **no** CLIENT_BLOCK or SERVER_BLOCK fields; it uses only the two client flags
below plus the existing `REQUEST_BLOCK.num_requests` / `DATA_BLOCK_LIST.count` headers (already
present at v>=8).

## SERVER_BLOCK field order (`xdr_server1`)

`version`, `error`, `idamerrorstack.nerrors`, `msg`; then at v>=7 `OSName`, `DOI`. Error stack
entries follow in `xdr_server2` (type, code, location, msg). **Protocol 11 adds nothing**: the
layout is identical at 10 and 11.
A server block carries at most `UDA_MAX_ERRORS` (30) error records, at every protocol version: the
receiver stores them in a fixed array, so `xdr_server1`/`xdr_server2` refuse a larger
`nerrors` (decode fails; no records are read). No position is reserved for new fields: `xdr_server1` does not
cap at the received `version`, and on the first exchange the client decodes at its own
`client_version`, so a new field would break a newer client talking to an older server. Adding
SERVER_BLOCK fields first requires `xdr_server1` to cap at `str->version`.

## Client flags (`CLIENT_BLOCK.clientFlags`, `udaDefines.h`)

Bits 0-9 (values 1-512): see `udaDefines.h`. Bits 13-31 are free.

| Bit | Value | Name |
|-----|-------|------|
| 10 | 1024 | `CLIENTFLAG_AUTHENTICATE` (v11; gates the auth block) |
| 11 | 2048 | `CLIENTFLAG_BATCH_REPLY` (v11; extended get-batch reply layout) |
| 12 | 4096 | `CLIENTFLAG_BATCH_COLLECT` (v11; with BATCH_REPLY, per-request errors instead of fail-fast) |

`CLIENTFLAG_FULLRESET` (-1) is a local reset mask, never a wire value. Overlap is rejected at
compile time (`static_assert` in `xdrlib.cpp`). Private flags are unchanged in v11.

## Get-batch reply layout

A batch is one request block with `num_requests` = N, one server block, and a data block list.
`environment->protocol_version` is the lower of the two peers' versions.

**Legacy layout** (negotiated version < 11, or the client did not set `CLIENTFLAG_BATCH_REPLY`; `idamGetBatchAPI` and the wrappers' calls without a policy never do): unchanged
from 2.9. Any error on the server fails the whole reply with the first error of the stack. With
`get_meta` one set of metadata follows the server block (the client replicates the last request's
for every handle). Nothing about a legacy exchange differs between 2.9 and 2.10.

**Extended layout** (both peers at 11 or later and `CLIENTFLAG_BATCH_REPLY` set; the server's
reply layout is decided by the flags in the client block it received):

| Reply | Contents |
|-------|----------|
| Error | server block (error stack as usual), `int failed_index`, end of record |
| Success | server block, data block list, if `get_meta` then per block a `bool_t` present flag and, when present, the 5 metadata records, end of record, then the hierarchical data of the blocks with `errcode == 0` |

* The data block list has exactly one block per request, in request order. In fail-fast mode (no
  `CLIENTFLAG_BATCH_COLLECT`) every block has `errcode == 0`: the first failing request fails the
  reply and `failed_index` is its index, or -1 if the error cannot be attributed to a request.
* With `CLIENTFLAG_BATCH_COLLECT` a failing request does not stop the batch. Its block has
  `errcode != 0`, `error_msg`, `data_n == 0` and `opaque_type == UDA_OPAQUE_TYPE_UNKNOWN`; the reply
  is a success reply even if every block failed. `failed_index` is always -1 in an error reply.
  An invalid compressed-dimension model on one item fails only that item, with error 44 (`UNCOMPRESS_INVALID_MODEL`) or 45 (`UNCOMPRESS_UNKNOWN_METHOD`); a memory-allocation failure while expanding dimensions remains a connection-level error.
* The metadata present flag is `errcode == 0` for the block, so each request carries its own
  metadata, not the last request's.
* The receiver validates the block count against `num_requests` before allocating.

**Older peers.** A client that must not send the flags to an old server never sets them: both flags
are cleared from the client block unless the negotiated version is 11 or later. A collect request, or
metadata for more than one request, against an older server cannot be expressed in the legacy layout,
so the client does not send it and fails with `UDA_BATCH_UNSUPPORTED` (18006), leaving the
connection usable. An older client never sets the flags, and a v11 server then replies in the legacy
layout. A cancel (`UDA_REQUEST_CANCELLED`) is a whole-call failure in every layout.

The dimension compression models (`DIMS::method`) are on [Dimension compression models]({{ '/protocol/dimension-compression/' | relative_url }}).
