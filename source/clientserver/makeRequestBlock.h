#ifndef UDA_CLIENSERVER_MAKEREQUESTBLOCK_H
#define UDA_CLIENSERVER_MAKEREQUESTBLOCK_H

#include <plugins/pluginStructs.h>

#include "udaStructs.h"
#include "udaDiagnostics.h"
#include "export.h"

#ifdef __cplusplus
extern "C" {
#endif

// Request parsing. These report errors and traces only through the diagnostics context they are given (see
// clientserver/udaDiagnostics.h); plugins pass udaPluginDiagnostics(plugin_interface).

LIBRARY_API int udaMakeRequestBlock(const UDA_DIAGNOSTICS* diag, REQUEST_BLOCK* request_block, PLUGINLIST pluginList,
                                    const ENVIRONMENT* environment);
LIBRARY_API int udaMakeRequestData(const UDA_DIAGNOSTICS* diag, REQUEST_DATA* request, PLUGINLIST pluginList,
                                   const ENVIRONMENT* environment);
LIBRARY_API int udaNameValuePairs(const UDA_DIAGNOSTICS* diag, const char* pairList, NAMEVALUELIST* nameValueList,
                                  unsigned short strip);
/**
 * Replaces each $NAME in path, in place, with the value of that environment variable (NAME runs to the next '/').
 * capacity is the size of the buffer path points to. Returns 0, or an error (also recorded on diag) if path has a '$'
 * and is not terminated within capacity, or the expanded path does not fit; path is then unchanged. A path with no '$'
 * is not looked at. A name that is empty or not set is left as written.
 */
LIBRARY_API int udaExpandEnvironmentVariablesBounded(const UDA_DIAGNOSTICS* diag, char* path, size_t capacity);
/// As above for a buffer of STRING_LENGTH characters, without a result: a path that does not fit is left unchanged
LIBRARY_API void udaExpandEnvironmentVariables(const UDA_DIAGNOSTICS* diag, char* path);
LIBRARY_API void freeNameValueList(NAMEVALUELIST* nameValueList);

#ifndef UDA_NO_GLOBAL_DIAGNOSTICS
// Legacy forms: report through the calling library's own error stack and logger (udaGlobalDiagnostics())
UDA_PLUGIN_DEPRECATED("use udaMakeRequestBlock(&diag, ...) with diag = udaPluginDiagnostics(plugin_interface)")
LIBRARY_API int make_request_block(REQUEST_BLOCK* request_block, PLUGINLIST pluginList, const ENVIRONMENT* environment);
UDA_PLUGIN_DEPRECATED("use udaMakeRequestData(&diag, ...) with diag = udaPluginDiagnostics(plugin_interface)")
LIBRARY_API int makeRequestData(REQUEST_DATA* request, PLUGINLIST pluginList, const ENVIRONMENT* environment);
UDA_PLUGIN_DEPRECATED("use udaNameValuePairs(&diag, ...) with diag = udaPluginDiagnostics(plugin_interface)")
LIBRARY_API int name_value_pairs(const char* pairList, NAMEVALUELIST* nameValueList, unsigned short strip);
UDA_PLUGIN_DEPRECATED("use udaExpandEnvironmentVariablesBounded(&diag, path, capacity) with diag = udaPluginDiagnostics(plugin_interface)")
LIBRARY_API void expand_environment_variables(char* path);
#endif

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENSERVER_MAKEREQUESTBLOCK_H
