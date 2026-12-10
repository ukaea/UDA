#ifndef UDA_CLIENT_UDAGETAPI_H
#define UDA_CLIENT_UDAGETAPI_H

#include <clientserver/export.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef FATCLIENT
#  define idamGetAPI idamGetAPIFat
#  define idamGetBatchAPI idamGetBatchAPIFat
#  define idamGetAPIWithHost idamGetAPIWithHostFat
#  define idamGetBatchAPIWithHost idamGetBatchAPIWithHostFat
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
 * @return 1 if the abort was initiated (server termination is not confirmed),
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

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENT_UDAGETAPI_H

