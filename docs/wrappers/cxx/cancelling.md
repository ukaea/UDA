---
layout: default
title: Cancelling requests
nav_order: 1
parent: C++
grand_parent: Wrappers
---

## Cancelling requests

`uda::Client::cancel()` aborts the server session of a request in progress on
another thread, which then throws `uda::CancelledException`; the next request
reconnects. `uda::Client::setInterruptCancel(true)` lets Ctrl-C do the same (off by
default; process-wide, for single-threaded tools; explicit `cancel()` is independent of it). See [cancelling requests]({{ '/client_usage/cancelling/' | relative_url }}) for the
details and limitations, which are those of the C API.
