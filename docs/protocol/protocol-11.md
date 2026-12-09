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
| 9 | **`compressDim` (int)** | **11 (reserved; pending bugfix/compress-dims, not yet in code)** | unconditional at v>=11. Absent below 11: receiver keeps the default (`COMPRESS_DIM`, compression on) |
| 10 | AUTHENTICATION_BLOCK: `authentication_type`, `payload_length`, `payload` | 11 (present) | only if `clientFlags & CLIENTFLAG_AUTHENTICATE` |

Ordering rule: unconditional v11 fields go before the flag-conditional auth block. The auth block
is variable-presence, so anything placed after it would have a position that depends on a flag.
Any further 2.10 CLIENT_BLOCK field is appended between 9 and 10 (unconditional) in the same way.

Get-batch adds **no** CLIENT_BLOCK or SERVER_BLOCK fields; it uses only the two client flags
below plus the existing `REQUEST_BLOCK.num_requests` / `DATA_BLOCK_LIST.count` headers (already
present at v>=8).

## SERVER_BLOCK field order (`xdr_server1`)

`version`, `error`, `idamerrorstack.nerrors`, `msg`; then at v>=7 `OSName`, `DOI`. Error stack
entries follow in `xdr_server2` (type, code, location, msg). **Protocol 11 adds nothing**: the
layout is identical at 10 and 11. No position is reserved for new fields: `xdr_server1` does not
cap at the received `version`, and on the first exchange the client decodes at its own
`client_version`, so a new field would break a newer client talking to an older server. Adding
SERVER_BLOCK fields first requires `xdr_server1` to cap at `str->version`.

## Client flags (`CLIENT_BLOCK.clientFlags`, `udaDefines.h`)

Bits 0-9 (values 1-512): see `udaDefines.h`. Bits 13-31 are free.

| Bit | Value | Name |
|-----|-------|------|
| 10 | 1024 | `CLIENTFLAG_AUTHENTICATE` (v11; gates the auth block) |
| 11 | 2048 | `CLIENTFLAG_BATCH_REPLY` (v11, reserved for get-batch) |
| 12 | 4096 | `CLIENTFLAG_BATCH_COLLECT` (v11, reserved for get-batch) |

`CLIENTFLAG_FULLRESET` (-1) is a local reset mask, never a wire value. Overlap is rejected at
compile time (`static_assert` in `xdrlib.cpp`). Private flags are unchanged in v11.
