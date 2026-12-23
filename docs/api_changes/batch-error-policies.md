---
layout: default
title: Batch requests and error policies
parent: API changes
nav_order: 2
---

# Batch requests and error policies (2.10)

Nothing changes unless you ask. `idamGetBatchAPI`, `uda::Client::get_batch(signals, sources)` and
`pyuda.Client.get_batch(signals, sources)` fail as a whole when any request fails, with the same exception
type as before (a client-side failure is a `ClientException`, a server-side one a `ServerException`).

The default is the original batch in every language: the original reply layout and exceptions, with any server. What is new is opt-in and per call (there is no sticky client property):

| API | Raise (opt-in, all or nothing, says which request failed) | Collect (opt-in) |
|-----|--------------------------------|------------------|
| C | `idamGetBatchAPIEx(..., UDA_BATCH_RAISE, items, &failure)` | `UDA_BATCH_COLLECT` |
| C++ | `get_batch(..., BatchErrorPolicy::Raise)` throws `BatchServerException` / `BatchProtocolException` | `BatchErrorPolicy::Collect` returns a `BatchItem` per request (`result` or `error`) |
| Python | `get_batch(..., errors="raise")` raises `BatchServerError` / `BatchClientError` | `errors="collect"` returns `BatchItem(data, error)` per request; the request's metadata is `data.meta` |

The batch exceptions derive from the exception `get()` would have thrown for that failure, so existing
handlers still catch them, and add `index`, `signal`, `source` and `code`. A cancel (`udaCancelAPI`,
`Client.cancel()`) fails the whole call with `UDA_REQUEST_CANCELLED` / `CancelledException` under either
policy and is never reported as the error of a request. The new C++ overloads take the policy as the last
argument; the existing overloads are untouched.

Collect, and metadata (`get_meta`) for more than one request with a policy, need protocol version 11 on both
client and server. Against an older server they fail with `UDA_BATCH_UNSUPPORTED` (18006) without sending the
request and leave the connection usable; the raise policy without `get_meta` keeps working in the legacy layout, and
a call without a policy (which is the original batch) keeps working with `get_meta` too. `UDA_INVALID_BATCH_ARGUMENT`
(18007) reports a bad argument.

Differences from the legacy behaviour that remain. `idamGetBatchAPI` and the policy-less wrappers keep the
legacy wire layout and results; the only change to them is the first bullet.

* They now reject a null `handles` array or a negative count instead of leaving the result undefined.
* Only the calls that take a policy (including raise) use the extended reply layout when both peers are at protocol 11:
  with `get_meta` each request's handle carries that request's own metadata, where the legacy layout gave every
  handle the metadata of the last request, and a failed request is reported with its index. Against an older peer
  they use the legacy layout, with the metadata behaviour of old.
* The fat client has no server to ask: the policy calls (`idamGetBatchAPIEx`) return `UDA_BATCH_UNSUPPORTED` for both
  policies; use `idamGetBatchAPI`.
