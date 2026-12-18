---
layout: default
title: Batch requests
nav_order: 1
parent: Python
grand_parent: Wrappers
---

# Python: batch requests

`Client.get_batch(signals, sources)` gets several signals in one round trip. By default it is the original
all-or-nothing batch: it returns the data in order, and a failure raises the `ServerException` or `ClientException`
it always did, with any server.

`errors="raise"` is the same but says which request failed: a `BatchServerError` or `BatchClientError`, subclasses
of `ServerException` / `ClientException` (so existing handlers still catch them), with `index`, `signal`, `source`
and `code`:

```python
try:
    results = client.get_batch(["TESTPLUGIN::scalartest()", "NO::such()"], "", errors="raise")
except pyuda.ServerException as error:        # as before
    print(error.index, error.signal)           # on a BatchServerError
```

`errors="collect"` returns a `BatchItem(data, error)` for every request instead; a failed request has its
exception in `error`, not raised. The choice applies to that call only. With the `get_meta` property, the policies
give each result its own request's metadata (`data.meta`), where the default gives every result the last
request's. Both policies need protocol 11 on client and server and otherwise raise with code 18006 if collecting
(or if requesting metadata for several requests). `Client.cancel()` aborts the whole batch under every policy
(`CancelledException`, never an item's error); pass `cancellable=True` as for `get()`.
