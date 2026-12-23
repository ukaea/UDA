---
layout: default
title: Dimension compression models
parent: Wire protocol
nav_order: 2
---

# Dimension compression models

For how to use or disable dimension compression from a client, see [Dimension compression]({{ '/client_usage/dimension-compression/' | relative_url }}). This page is the wire specification.

A dimension with `compressed = 1` is sent as a model instead of an array. The decoder evaluates element `i` in the
dimension's own type `T` for `float` and `double`, and in `double` for integer types (the result is then converted
to `T`; an integer model must stay inside the range of `T`). All arithmetic is IEEE-754 binary32/binary64 with
round-to-nearest-even, with no extended precision intermediates.

| Method | Wire content | Element `i` |
|---|---|---|
| 0 | `dim0`, `diff` (doubles) | `dim0 + i*diff`, **unfused**: the product `i*diff` is rounded to `T`, then the sum is rounded to `T` |
| 1 | `sams[]`, `offs[]`, `ints[]` | per domain `d`, element `j`: `fma(j, ints[d], offs[d])` |
| 2 | `offs[]` | explicit values |
| 3 | `offs[0]`, `ints[0]` | `fma(i, ints[0], offs[0])` |
| 4 | `dim0`, `diff` (doubles) | `fma(i, diff, dim0)`: **one** rounding of the exact value `i*diff + dim0` to `T` |

**Normative details**

- *Index.* `i` is converted to the evaluation type first (`float` for float dimensions, so an index above 2^24 is
  rounded before it is used; `double` for the integer types). For methods 1 and 3 the same applies to `j` and `i`.
- *Integer result.* For integer dimensions the value computed in `double` is converted with `std::round`, that is
  rounded to the nearest integer with halves away from zero, and must lie inside the range of `T`. Steps need not be
  integral, and a step may be negative even for an unsigned `T`, provided every produced value is in range.
- *Types.* `UDA_TYPE_CHAR` is a **signed** 8-bit integer to the codec on every platform, whatever the signedness of
  the platform's plain `char` (so a model whose values leave -128..127 is invalid even where `char` is unsigned);
  `UDA_TYPE_UNSIGNED_CHAR` is unsigned. Bytes are never reinterpreted: only the range checks depend on this. A server
  does not compress `UDA_TYPE_CHAR` dimensions for peers below protocol 11, because their decoder uses the platform's
  plain `char`.
  Arrays are not reinterpreted, but a model's `dim0` and `diff` are read as signed. A protocol 10 peer on a platform
  where plain `char` is unsigned (for example a 2.9.3 server on aarch64 Linux) that sends a compressed `CHAR` dimension
  with values 128..255 is therefore rejected by a protocol 11 client with error 44, where a 2.9.3 client on that
  platform decoded it. This is the accepted cost of a platform-independent rule.
  When the model's origin is above 127 the error message names server version 2.10 as the minimum.
- *Receiver validation.* Before writing anything, a receiver rejects a model with `UNCOMPRESS_INVALID_MODEL` (44) when:
  `dim_n` is negative; for method 2 or 3, `udoms != dim_n` or a required `offs` / `ints` array is absent; for method 1,
  any `sams[d] < 0`, `sum(sams) != dim_n`, or a required array is absent; for methods 0, 1, 3 and 4, the origin or the last
  element (`origin + (count-1)*step`, taken in `double`) is not representable in `T`, or the step is not finite (and,
  for `float` and `double`, not representable in `T`). An unknown `method` is rejected with `UNCOMPRESS_UNKNOWN_METHOD` (45). A compressed dimension of an unsupported data type is rejected with `UNKNOWN_DATA_TYPE` (41). Protocol 10 peers
  accepted a method 3 model with `udoms < dim_n` (and decoded only `udoms` elements); protocol 11 does not.

A server applies the same end point check to every model it chooses, and sends the array when no candidate passes: near
the largest `float` or `double` a model can evaluate exactly and still fail the check, which is made in `double`.

For `float` and `double` dimensions, `dim0` and `diff` are converted from double to `T` first (exact for values the server derived from a `T` array).
Implementations must not contract method 0 into a fused operation, and must not compute method 4 in a wider type and
then narrow it (that double rounds). `test/compress_dims/gen_golden_vectors.py` generates bit-exact vectors
(including a case where narrowing a double fma to `float` is wrong) from exact rational arithmetic; the unit tests
compare against those constants.

**Method 4 is only sent to peers at protocol 11 or later.** A server never sends it to a peer below 11, including
when it forwards a dimension it received compressed: it expands the dimension first.

**Native `long` dimensions.** `UDA_TYPE_LONG` and `UDA_TYPE_UNSIGNED_LONG` are 32 bits wide on the wire and on receivers
whose `long` is 4 bytes, which reject a model that leaves that range. A server whose `long` is 8 bytes therefore sends
a dimension with any value outside it, the end point of a model included, as `UDA_TYPE_LONG64` or
`UDA_TYPE_UNSIGNED_LONG64`: with the same `dim0` and `diff` for methods 0 and 4, and as an array otherwise, which is also
what a peer below protocol 11 is sent. Both types are evaluated in `double`, so the values do not change.

**Peers below protocol 11.** Their decoder knows methods 0-3, cannot decode 64-bit dimensions, and evaluates
method 0 by cumulative addition in the native type of a step truncated to that type (`d[i] = d[i-1] + diff`), and
methods 1 and 3 as `offs + (T)j*ints` in `T`. A server only sends such a peer a compressed dimension that this
decoder reproduces bit for bit, and sends the array otherwise.

**Behaviour change when a protocol 11 client talks to a protocol 10 server.** A 2.9.3 server compresses with
method 0, and a protocol 11 client decodes method 0 as `dim0 + i*diff`, not by cumulative addition. The decoded values
can therefore differ in the last bits from what a 2.9.3 client shows for the same data (the 2.9.3 server derived
`dim0` and `diff` from the mean step without checking that either decoder reproduces the array). Protocol 11
servers do not have this problem because they only compress when the values are reproduced exactly.

**Platform note (Windows).** Method 4 relies on a single-rounding `fma` for `float` as well as `double`. The unit test
`TestCompressDim` checks it against fixed bit patterns, including a case where a double fma narrowed to `float` is
wrong, and runs in the Windows CI job. mingw-w64's `fmaf` has in the past been implemented that way, so if that test
fails on a MinGW build the toolchain's `fmaf` is not IEEE-correct: the build is not interoperable with other
platforms for method 4 float dimensions until the codec uses its own correctly rounded fma.
