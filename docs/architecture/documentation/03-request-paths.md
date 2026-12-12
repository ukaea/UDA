# Requests, results, and native interfaces

## Remote GET and batch GET

A GET builds one `REQUEST_DATA` entry from a signal and source. A batch groups
entries in a `REQUEST_BLOCK` and uses the same connection and exchange. Until
`feature/get-batch-policy-2.10` is merged, any error fails the whole batch, as before.
That branch adds opt-in policies: raise with the index of the failed request, or collect
a per-request error. In collect mode it is intended that a request whose dimension model
fails validation is reported for that request while the rest of the batch continues
(uda-8xg.48, which depends on uda-8xg.17). Both policies need protocol 11 and the client
flags `CLIENTFLAG_BATCH_REPLY` and `CLIENTFLAG_BATCH_COLLECT`. On a new
connection, the client and server exchange initial client/server state and select a
protocol version. Requests on an open connection send client properties followed by
the request block.

![](embed:RemoteDataRequest)

![](embed:ThinClientGet)

The server decodes and routes the entries. A configured
Memcached hit supplies the retrieved data block and bypasses the plugin read.
On a miss, the plugin supplies a data block. The retrieval path can evaluate
derived signals and apply subsetting. The server can then apply requested output
conversions such as double-valued coordinates or scalar handling. The server writes a
`SERVER_BLOCK` with status and any errors, then sends the successful result blocks
with optional metadata and structured data as required by the exchange.

![](embed:ServerGet)

The client assigns native data handles to decoded results. The handle indexes
client-owned result storage, including typed data, dimensions, and attached error or
metadata fields. Native accessors read those fields. Callers release handles through the
native API or follow the lifetime rules of their language binding. When handle reuse is
enabled, the next allocation can replace the last result for the thread. With
`CLIENTFLAG_FREEREUSELASTHANDLE`, it also frees the previous result's storage.
Use borrowed pointers only while their owning result is live. Copy the data if it
needs to outlive that result.

![](embed:RequestAndResultCode)

## Connection lifecycle and failures

A new socket carries one initial exchange of `CLIENT_BLOCK` and `SERVER_BLOCK`
after transport setup. The peers use the lower protocol version: 11 for 2.10 on both
sides, 10 with a 2.9 peer. From protocol 11 the initial `CLIENT_BLOCK` can carry an
`AUTHENTICATION_BLOCK` with the bearer token, selected by `CLIENTFLAG_AUTHENTICATE`. The worker then
accepts further requests on the same socket. Each request sends current client
properties, including the timeout, before the request entries.

![](embed:ConnectionLifecycle)

A nonfatal request error can travel in the server block's error stack. The server
finishes that response without a data block list, and the client can reuse an open
connection. If the connection fails before the client can decode a status block,
the caller gets a local transport or protocol error. The client can close the failed
socket and establish a new connection on a later call.

For explicit shutdown the client sends a client block with `CLIENTFLAG_CLOSEDOWN`
and a zero timeout. The worker can also exit when the connection closes or its
wait exceeds the configured timeout. The server waits for the client with `poll()`
rather than repeated timed reads, and writes complete records even when the socket
accepts only part of a write. Client and TLS writes block `SIGPIPE` for the calling
thread only, so a closed peer is reported as an error rather than ending the process.
Pending (`bugfix/server-nodelay-2.10`): the server sets `TCP_NODELAY` on the socket it
inherits, so small replies are not delayed.

## Cancelling a request

A long-running GET can be aborted. Another thread calls `udaCancelAPI()`
(`Client::cancel()` in C++, `Client.cancel()` with `cancellable=True` in pyuda). When
enabled, Ctrl-C does the same. The client sends one TCP urgent byte on the connection
and shuts the socket down, so the blocked call returns `UDA_REQUEST_CANCELLED` at once.
The per-connection server receives `SIGURG`, stops child processes started by its
plugins, and exits with status `128 + SIGURG`. The next request opens a new connection.
The server holds an abort while it reads a request and, for a PUT, until its reply is
sent, so a PUT is never left half written. No protocol version or capability is involved.
A 2.9 server, or one behind a proxy or tunnel that does not forward urgent data,
finishes the plugin call before it notices the closed connection. The client still
returns at once. The client library resets the cancel state in a forked child.

![](embed:CancelledRequest)

## XDR request and response records

The order below applies after the initial handshake. The negotiated protocol
version governs which payload types can be exchanged and how they are decoded.
`docs/protocol/protocol-11.md` is the authoritative field order and client-flag allocation
for protocol 11.

| Direction | Record | What it carries |
| --- | --- | --- |
| Client to server | `CLIENT_BLOCK` | Per-request options, protocol version, and flags. From protocol 11: `compressDim` (pending, under repair: `bugfix/compress-dims-2.10`) and, when `CLIENTFLAG_AUTHENTICATE` is set, the `AUTHENTICATION_BLOCK`. |
| Client to server | `REQUEST_BLOCK` | The signal and source entries. For a PUT, the client follows the request with its `PUTDATA_BLOCK_LIST`. |
| Server to client | `SERVER_BLOCK` | Status and the error stack. A request failure can end the response here. |
| Server to client | Optional metadata | Data system, system configuration, data source, signal, and signal description when requested. |
| Server to client | `DATA_BLOCK_LIST` | Typed results, dimensions, and per-result data errors. Regular dimensions can be sent as compressed models. Pending, under repair (`bugfix/compress-dims-2.10`, uda-8xg.17): the branch is intended to add lossless encodings for protocol 11 peers, to expand models that an older peer would decode differently, and to validate dimension models before sending so that an invalid model is reported as a request error rather than sent as a truncated record. |
| Server to client | Optional follow-on records | Additional data such as XML or XDR structures for applicable legacy compound results. |

![](embed:WireExchange)

## Cache behavior

| Cache | Conditions and effect |
| --- | --- |
| Client files | `CLIENTFLAG_FILECACHE` enables file writes. GET lookup is compiled under the Memcached-enabled guard and also depends on the file-cache flag. |
| Client Memcached | A build with libmemcached and `CLIENTFLAG_CACHE` enables GET lookup and response caching on the thin-client path. The file and Memcached lookups can mark an entry `REQUEST_CACHED`. As of `ece4e325` the client still exchanges records and consumes the server's result list, so a lookup is not a local-only response. |
| Server Memcached | With libmemcached available, the server looks up routed requests before retrieval. A hit skips the retrieval path, including any metadata lookup and plugin read. Requested output conversions follow the lookup or retrieval. |

The file cache uses `UDA_CACHE_DIR` and `UDA_CACHE_TABLE`. Both Memcached users
can select the endpoint with `UDA_CACHE_HOST` and `UDA_CACHE_PORT`, and cached
entries use the expiry set by `UDA_CACHE_EXPIRY`.

## Generic signal GET

For a generic signal, the retrieval path uses `UDA_METADATA_PLUGIN` to select a
registered, operational metadata function. The plugin resolves the signal name to
signal metadata and a data-source record. The server selects the data reader from
the resolved format or rebuilds the request when the metadata identifies a plugin
call. A failed lookup returns an error instead of dispatching the reader.

![](embed:GenericSignalGet)

External-user mode is a server configuration. Catalogue entries marked private
are unavailable to the metadata lookup in this mode. The standard data dispatch
path also checks a reader's visibility before invoking it.

## Embedded GET

The fat client passes the client block and prepared request to `fatServer`.
The embedded server initializes its plugin catalogue as needed, invokes selected
plugins, and applies requested processing. The caller receives native status and
result structures in-process and exposes them through data handles.

![](embed:FatClientRequest)

![](embed:EmbeddedGet)

## Forwarded GET and PUT

A request can select the `uda` forwarding plugin. That plugin calls the thin-client
API on the upstream host and port selected by routing or plugin parameters. It reads
data, metadata, and errors from the upstream result and populates the local result.
The original server replies on the original client connection.

![](embed:ForwardedGet)

For PUT, the client builds a request entry flagged for PUT and sends the
`PUTDATA_BLOCK_LIST` associated with it. The remote server receives the list before
data dispatch and the plugin receives it through its request context. The selected
plugin defines what the instruction and payload mean and whether it supports writing.
The server reports through its status and error path. The diagram shows a single
PUT, as exposed by the native `idamPutAPI` and `idamPutListAPI` calls.

![](embed:RemotePut)

## Plugin registration and invocation

During initialization the server reads the catalogue selected by `UDA_PLUGIN_CONFIG`,
combines configured entries with built-ins, and resolves their libraries and symbols.
The process-local registry stores the descriptor and the operational entry point.
A library or symbol that fails to load leaves no usable entry point for that plugin,
and a request for it reports that the plugin could not be loaded.
Two pending 2.10 changes affect this step. With `UDA_PLUGIN_LAZY_LOAD=1`
(`feature/lazy-plugin-loading-2.10`) the library is opened at the plugin's first use,
not at startup. The plugin ABI stamp (`feature/plugin-abi-stamp-2.10`) refuses a library
that was not built against this release's plugin headers, because the shared structures
changed layout in 2.10. A refused plugin must be rebuilt.

![](embed:PluginInitialisation)

After routing, the dispatcher constructs an `IDAM_PLUGIN_INTERFACE` for the chosen
entry point. The invocation context holds references to the request, caller properties,
environment, writable result, metadata, shared type and allocation tracking, and
registry. The interface version is the lower of the version registered in the
catalogue and the server's (2 in 2.10). Version 2 appends the verified token claims
(`auth_payload`, null without a token) followed by the host log sink. A plugin
registered for a newer version is refused. The plugin fills the result or reports an
error through its diagnostics (`UDA_PLUGIN_RAISE_ERROR`, `UDA_PLUGIN_LOG`). Plugins that
still use the deprecated API work through `libuda_plugins_legacy`, whose errors and log
lines the server collects. The dispatcher collects those errors for the caller.

![](embed:PluginRequestDispatch)

![](embed:PluginInvocationCode)
