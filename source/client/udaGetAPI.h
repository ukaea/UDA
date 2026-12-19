#ifndef UDA_CLIENT_UDAGETAPI_H
#define UDA_CLIENT_UDAGETAPI_H

#include <clientserver/export.h>
#include <clientserver/udaDefines.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef FATCLIENT
#  define idamGetAPI idamGetAPIFat
#  define idamGetBatchAPI idamGetBatchAPIFat
#  define idamGetAPIWithHost idamGetAPIWithHostFat
#  define idamGetBatchAPIWithHost idamGetBatchAPIWithHostFat
#  define idamGetBatchAPIEx idamGetBatchAPIExFat
#  define idamGetBatchAPIExWithHost idamGetBatchAPIExWithHostFat
#endif

/**
 * Abort the server session that a blocked UDA request is using (interim, best effort).
 *
 * Call from a thread other than the one blocked in the request, or from a signal
 * handler: it is thread-safe and async-signal-safe. The blocked request returns
 * UDA_REQUEST_CANCELLED (from udaClient.h). The whole session is aborted, including every request
 * of a batch, and the next request opens a new connection.
 *
 * The client side always unblocks. The server is terminated only when the TCP
 * urgent signal reaches it: this is the case for a server started per connection
 * by xinetd or systemd (Accept=yes), but not through SSH tunnels, TCP proxies or
 * firewalls that clear the URG flag; there the server stops when the plugin call
 * returns, as it does today.
 *
 * Only a get (idamGetAPI / idamGetBatchAPI) in progress can be cancelled. Calling it
 * while the session is idle, during a put, or while a connection is still being
 * established has no effect and returns 0.
 *
 * @return 1 if the abort was initiated (server termination is not confirmed; a get whose reply
 *         had already been read when the cancel arrived returns its data, so check the get's own result),
 *         0 if no get was in progress, or an abort is already pending,
 *        -1 if this build does not support cancellation (FATCLIENT).
 */
LIBRARY_API int udaCancelAPI(void);

/**
 * Let Ctrl-C abort a blocked get request (off by default; process-wide).
 *
 * When enabled, each get request installs a SIGINT handler (on Windows, a console
 * control handler for Ctrl-C) that calls udaCancelAPI() and then runs the handler
 * the application had installed, which still sees the interrupt. The request
 * returns UDA_REQUEST_CANCELLED. Nothing is installed if the application ignores
 * SIGINT or leaves it at its default (terminate) disposition, and the previous
 * handler is restored when the request returns, unless it was replaced meanwhile.
 *
 * @return the previous setting (0 or 1), or -1 if this build does not support it (FATCLIENT).
 */
LIBRARY_API int udaSetInterruptCancel(int enable);
LIBRARY_API int udaGetInterruptCancel(void);

/**
 * Override udaSetInterruptCancel() for get requests made on the calling thread:
 * 1 on, 0 off, negative to follow the process-wide setting again (the default).
 *
 * Lets a wrapper enable the behaviour only where Ctrl-C would interrupt the caller
 * anyway, e.g. Python's main thread, so requests on other threads are not aborted.
 *
 * @return 0, or -1 if this build does not support it (FATCLIENT).
 */
LIBRARY_API int udaSetThreadInterruptCancel(int setting);

LIBRARY_API int idamGetAPI(const char *data_object, const char *data_source);
LIBRARY_API int idamGetBatchAPI(const char** uda_signals, const char** sources, int count, int* handles);
LIBRARY_API int idamGetAPIWithHost(const char *data_object, const char *data_source, const char *host, int port);
LIBRARY_API int idamGetBatchAPIWithHost(const char** uda_signals, const char** sources, int count, int* handles, const char* host, int port);

/**
 * Batch requests with an error policy.
 *
 * idamGetBatchAPI keeps its original behaviour. The functions below add what it cannot report: which request failed
 * and why, and, with UDA_BATCH_COLLECT, the results of the requests that succeeded when others failed.
 *
 * `items` must have `count` elements; on return they are in input order. An item has a handle (free it with udaFree)
 * or, if UDA_BATCH_COLLECT and the request failed, handle -1 and its error. The policy is per call; it is not a client
 * property and nothing is left set afterwards.
 *
 * Returns 0 for a complete reply (with UDA_BATCH_COLLECT, even if every request failed). Otherwise a negative error
 * code, every item has handle -1 and `failure` (optional) describes the error: `failure->index` is the request it is
 * attributed to, or -1 if it belongs to the whole call (a cancelled request, a lost connection, or a server that cannot
 * say). With UDA_BATCH_RAISE any failed request fails the call, as for idamGetBatchAPI, now with its index.
 *
 * Both a cancelled call (UDA_REQUEST_CANCELLED) and the other whole-call failures are reported identically for both
 * policies and are never turned into per-item errors.
 *
 * UDA_BATCH_COLLECT, and metadata (the get_meta property) for more than one request, need both client and server to
 * use protocol version 11 or later; otherwise the call fails with -UDA_BATCH_UNSUPPORTED and nothing is sent.
 * Where the peers are older, UDA_BATCH_RAISE behaves as idamGetBatchAPI.
 */
typedef enum UdaBatchErrorPolicy {
    UDA_BATCH_RAISE = 0,
    UDA_BATCH_COLLECT = 1
} UDA_BATCH_ERROR_POLICY;

typedef struct UdaBatchError {
    int index;                 // Input index of the request; -1 for an error of the whole call
    int code;
    char message[STRING_LENGTH];
} UDA_BATCH_ERROR;

typedef struct UdaBatchItem {
    int handle;                // -1 for a failed request
    UDA_BATCH_ERROR error;     // Meaningful when handle is -1
} UDA_BATCH_ITEM;

LIBRARY_API int idamGetBatchAPIEx(const char** signals, const char** sources, int count, UDA_BATCH_ERROR_POLICY policy,
                                  UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure);
LIBRARY_API int idamGetBatchAPIExWithHost(const char** signals, const char** sources, int count,
                                          UDA_BATCH_ERROR_POLICY policy, UDA_BATCH_ITEM* items,
                                          UDA_BATCH_ERROR* failure, const char* host, int port);

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENT_UDAGETAPI_H

