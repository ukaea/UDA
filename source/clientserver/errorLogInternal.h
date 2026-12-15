#ifndef UDA_CLIENTSERVER_ERRORLOGINTERNAL_H
#define UDA_CLIENTSERVER_ERRORLOGINTERNAL_H

// Internal to the library and the server; not installed and not part of the plugin interface.
// The public error API is in errorLog.h.

#include <stddef.h>

#include "export.h"

#ifndef UDA_NO_GLOBAL_DIAGNOSTICS

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Remove the errors recorded since the stack held mark errors (udaNumErrors() at that time) and return how many there
 * were. The first removed message is copied to first_msg if it is not null (len is its size). For work whose failure
 * must not fail the request that triggered it, such as reading or writing a cache.
 */
LIBRARY_API int udaDiscardErrorsSince(int mark, char* first_msg, size_t len);

#ifdef __cplusplus
}
#endif

#endif // UDA_NO_GLOBAL_DIAGNOSTICS

#endif // UDA_CLIENTSERVER_ERRORLOGINTERNAL_H
