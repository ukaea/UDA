#ifndef UDA_CLIENTSERVER_ERRORLOG_H
#define UDA_CLIENTSERVER_ERRORLOG_H

#include <clientserver/udaStructs.h>
#include <clientserver/udaDiagnostics.h>
#include "export.h"
#include <time.h>

#define UDA_DATE_LENGTH    27

//--------------------------------------------------------
// Error Management
//
// The functions below use the error stack held by the library they are compiled into (the client or the server).
// Code without one reports through an explicit UDA_DIAGNOSTICS context instead (clientserver/udaDiagnostics.h), so
// these are not declared for it (see UDA_NO_GLOBAL_DIAGNOSTICS in export.h). Plugins report through their interface
// (UDA_PLUGIN_RAISE_ERROR and friends in plugins/udaPlugin.h): the forms marked deprecated are only provided to them
// by libuda_plugins_legacy, until 3.0.

#ifndef UDA_NO_GLOBAL_DIAGNOSTICS

#ifdef __cplusplus
extern "C" {
#endif

#define UDA_ERROR_DEPRECATED UDA_PLUGIN_DEPRECATED("plugins should record errors on their interface with " \
                                                   "UDA_PLUGIN_RAISE_ERROR or UDA_PLUGIN_ADD_ERROR (plugins/udaPlugin.h)")

UDA_ERROR_DEPRECATED LIBRARY_API int udaNumErrors(void);
UDA_ERROR_DEPRECATED LIBRARY_API void initUdaErrorStack(void);
UDA_ERROR_DEPRECATED LIBRARY_API void printIdamErrorStack(void);
UDA_ERROR_DEPRECATED LIBRARY_API void addIdamError(int type, const char* location, int code, const char* msg);
UDA_ERROR_DEPRECATED LIBRARY_API void concatUdaError(UDA_ERROR_STACK* errorstackout);
UDA_ERROR_DEPRECATED LIBRARY_API void freeIdamErrorStack(UDA_ERROR_STACK* errorstack);
UDA_ERROR_DEPRECATED LIBRARY_API void closeUdaError(void);

/**
 * Remove the errors recorded since the stack held mark errors (udaNumErrors() at that time) and return how many there
 * were. The first removed message is copied to first_msg if it is not null (len is its size). For work whose failure
 * must not fail the request that triggered it, such as writing a cache.
 */
LIBRARY_API int udaDiscardErrorsSince(int mark, char* first_msg, size_t len);

LIBRARY_API void udaErrorLog(CLIENT_BLOCK client_block, REQUEST_BLOCK request_block, UDA_ERROR_STACK* error_stack);

/**
 * Append the records of source, unchanged and in order, to this library's error stack, then empty source. A record
 * identical to one already on this library's stack is skipped: it is a copy of it, made by a plugin that bound to this
 * library's concatUdaError() (on Linux, a plugin using the deprecated API can bind to the server's own copy).
 */
LIBRARY_API void udaMoveErrorsFromStack(UDA_ERROR_STACK* source);

/**
 * Move this library's error stack onto server_block->idamerrorstack, then set the server block's error code and
 * message from its first record (the root cause). A failed request (request_err != 0) that recorded no error gets
 * a fallback record carrying request_err, so the response header and the error records always agree.
 */
LIBRARY_API void udaMoveErrorsToServerBlock(SERVER_BLOCK* server_block, int request_err);

/**
 * A diagnostics context that forwards to this library's own error stack (addIdamError()) and logger (udaLog()).
 * Used by the client and server when calling shared helpers that take a UDA_DIAGNOSTICS.
 */
LIBRARY_API UDA_DIAGNOSTICS udaGlobalDiagnostics(void);

#ifdef __cplusplus
}
#endif

#define UDA_ADD_ERROR(ERR, MSG) addIdamError(UDA_CODE_ERROR_TYPE, __func__, ERR, MSG)
#define UDA_ADD_SYS_ERROR(MSG) addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, errno, MSG)
#define UDA_THROW_ERROR(ERR, MSG) addIdamError(UDA_CODE_ERROR_TYPE, __func__, ERR, MSG); return ERR;

#endif // UDA_NO_GLOBAL_DIAGNOSTICS

#endif // UDA_CLIENTSERVER_ERRORLOG_H
