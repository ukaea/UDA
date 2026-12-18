---
layout: default
title: Batch requests
nav_order: 6
parent: Using the UDA client
---

# Batch requests with the C API

In Python and C++ the same calls are `get_batch`: see [Python]({{ '/wrappers/python/batch/' | relative_url }}) and [C++]({{ '/wrappers/cxx/' | relative_url }}).

Several signals can be fetched in one round trip, which matters on a high-latency link:

```c
const char* signals[] = {"TESTPLUGIN::scalartest()", "TESTPLUGIN::test12()"};
const char* sources[] = {"", ""};
int handles[2];
int rc = idamGetBatchAPI(signals, sources, 2, handles);   // all or nothing, as always
```

`idamGetBatchAPIEx` (not in the fat client, where it returns `UDA_BATCH_UNSUPPORTED`) also tells you which request failed, and with `UDA_BATCH_COLLECT` returns the results
of the others:

```c
UDA_BATCH_ITEM items[2];
UDA_BATCH_ERROR failure;
int rc = idamGetBatchAPIEx(signals, sources, 2, UDA_BATCH_COLLECT, items, &failure);
// rc == 0: for each item, items[i].handle >= 0 or items[i].error.{index, code, message}
// rc < 0: the whole call failed (failure.index is the request, or -1)
```

The policy applies to that call only. Raise mode fails the whole call at the first failing request and
reports its index in `failure`. Collect, and metadata for more than one request, need protocol 11 on both
peers, otherwise the call fails with `UDA_BATCH_UNSUPPORTED` (18006) and the connection remains usable.
In C++ use `client.get_batch(signals, sources, uda::BatchErrorPolicy::Collect)`; in Python
`client.get_batch(signals, sources, errors="collect")`. Without a policy the batch is the original one. See [API changes]({{ '/api_changes/' | relative_url }}).

In collect mode, an invalid compressed-dimension model on one item fails only that item, with error 44 (`UNCOMPRESS_INVALID_MODEL`) or 45 (`UNCOMPRESS_UNKNOWN_METHOD`); a memory-allocation failure while expanding dimensions remains a connection-level error.

