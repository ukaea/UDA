#ifndef UDA_PLUGINS_UDAPLUGIN_H
#define UDA_PLUGINS_UDAPLUGIN_H

#include <stdbool.h>

#include <clientserver/udaStructs.h>
#include <logging/logging.h>
#include <clientserver/errorLog.h>
#include <clientserver/udaDiagnostics.h>
#include <plugins/pluginStructs.h>
#include <clientserver/export.h>
#include "clientserver/udaTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAXFUNCTIONNAME     256

// plugin State

#define UDA_PLUGIN_INTERNAL          0
#define UDA_PLUGIN_EXTERNAL          1           // The plugin resides in an external shared library
#define UDA_PLUGIN_NOT_OPERATIONAL   0
#define UDA_PLUGIN_OPERATIONAL       1

// privacy

#define UDA_PLUGIN_PRIVATE       1           // Only internal users can use the service (access the data!)
#define UDA_PLUGIN_PUBLIC        0           // All users - internal and external - can use the service

typedef void (* ADDIDAMERRORFUNP)(UDA_ERROR_STACK*, int, char*, int, char*);   // Write to the Error Log

#if defined(__GNUC__) || defined(__clang__)
#  define UDA_PLUGIN_PRINTF_FORMAT(FMT_INDEX, ARGS_INDEX) __attribute__((format(printf, FMT_INDEX, ARGS_INDEX)))
#else
#  define UDA_PLUGIN_PRINTF_FORMAT(FMT_INDEX, ARGS_INDEX)
#endif

// Prototypes

/**
 * Call another plugin from within a plugin.
 *
 * The child runs with an empty error stack and the parent's logging context. Child error records are appended,
 * in order, to the parent's error_stack (the parent interface object is the host's and is written to even though
 * the pointer is declared const, as the child already writes to the parent's data_block). A child failure is
 * returned before any subsetting is attempted.
 */
LIBRARY_API int callPlugin(const PLUGINLIST* pluginlist, const char* request, const IDAM_PLUGIN_INTERFACE* old_plugin_interface);

/**
 * Writable form of callPlugin(), preferred for new code.
 */
LIBRARY_API int udaCallPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* request);

/**
 * Call a plugin's entry point with a child interface the caller has already built (the lower-level step of
 * udaCallPlugin(), for a plugin that finds the plugin itself). The call is made the way the server makes it: the
 * child's log is the parent's, labelled with the plugin's name, and a plugin using the deprecated API has its errors
 * and log connected, so its errors arrive on child->error_stack. Calling plugin->idamPlugin() directly skips this.
 * child->interfaceVersion must already be set (see udaNegotiatePluginInterfaceVersion()).
 */
LIBRARY_API int udaDispatchPlugin(const IDAM_PLUGIN_INTERFACE* parent, const PLUGIN_DATA* plugin,
                                  IDAM_PLUGIN_INTERFACE* child);

/**
 * For hosts: name the interface the host is passing to the plugin about to run on this thread, and return the one it
 * replaces (restore it after the call). A plugin registered for interface version 1 that uses the version 2 logging or
 * claims API is warned about only for this interface, which the host built full-size; no field of any other interface
 * is read for that. udaDispatchPlugin() and the server's udaInvokePlugin() do this.
 */
LIBRARY_API const IDAM_PLUGIN_INTERFACE* udaPluginSetHostInterface(const IDAM_PLUGIN_INTERFACE* plugin_interface);

#ifdef __cplusplus
/** Sets the host interface for the scope and restores the previous one on exit, however the scope is left. */
class UdaHostInterfaceScope {
public:
    explicit UdaHostInterfaceScope(const IDAM_PLUGIN_INTERFACE* plugin_interface)
        : previous_(udaPluginSetHostInterface(plugin_interface)) {}
    ~UdaHostInterfaceScope() { udaPluginSetHostInterface(previous_); }
    UdaHostInterfaceScope(const UdaHostInterfaceScope&) = delete;
    UdaHostInterfaceScope& operator=(const UdaHostInterfaceScope&) = delete;
private:
    const IDAM_PLUGIN_INTERFACE* previous_;
};
#endif

/** TEST ONLY: forget which plugins have been warned about. The warning is otherwise once per plugin per process. */
LIBRARY_API void udaPluginResetVersionWarnings();

//--------------------------------------------------------------------------------------------------------------------
// Error reporting through the plugin interface
//
// These write directly to plugin_interface->error_stack, which is how errors reach the server. They never touch
// library-global error state, so they work regardless of which UDA library instance a plugin is bound to.

/**
 * Append an error record to the interface's error stack.
 * @return 0 on success, nonzero if the record could not be stored (logging and return codes should not depend on it)
 */
LIBRARY_API int udaPluginAddError(IDAM_PLUGIN_INTERFACE* plugin_interface, int type, const char* location, int code,
                                  const char* msg);
LIBRARY_API int udaPluginAddErrorF(IDAM_PLUGIN_INTERFACE* plugin_interface, int type, const char* location, int code,
                                   const char* fmt, ...) UDA_PLUGIN_PRINTF_FORMAT(5, 6);

//--------------------------------------------------------------------------------------------------------------------
// Logging through the plugin interface
//
// With interface version >= 2 and a host log_function, diagnostics go to the host's configured sinks (never to the
// protocol streams), where they are written in the same layout as the host's own log lines. Under an older host
// plugin logging is a no-op.

LIBRARY_API bool udaPluginLogEnabled(const IDAM_PLUGIN_INTERFACE* plugin_interface, int level);
LIBRARY_API void udaPluginLog(const IDAM_PLUGIN_INTERFACE* plugin_interface, int level, const char* file, int line,
                              const char* fmt, ...) UDA_PLUGIN_PRINTF_FORMAT(5, 6);

/**
 * A diagnostics context for the shared helpers that take one (udaMakeRequestData(), udaExpandEnvironmentVariables(),
 * udaServerSubsetData(), udaPrintDataBlock(), ...): their errors are recorded on plugin_interface->error_stack and
 * their traces go to the host's log. The context points into plugin_interface, so use it only during this call.
 */
LIBRARY_API UDA_DIAGNOSTICS udaPluginDiagnostics(IDAM_PLUGIN_INTERFACE* plugin_interface);

// udaCreatePluginInterface() / udaFreePluginInterface() create a full host environment (server environment and
// plugin list) and so are host functions: they are declared in server/pluginInterface.h and live in the server.

LIBRARY_API const char* authPayloadValue(const char* key, const IDAM_PLUGIN_INTERFACE* plugin_interface);

// Navigate a claim path into the verified JWT payload. The path syntax is
// documented in docs/authentication.md ("Verified claims in plugins") and is the same as in
// UDA_SERVER_OIDC_REQUIRED_CLAIMS.
// Examples:
//   authPayloadPath("preferred_username", pi)  → same as authPayloadValue
//   authPayloadPath("realm_access.roles[0]", pi) → first element of the roles array
//   authPayloadPath("resource_access.uda-client.roles[1]", pi) → nested navigation
//   authPayloadPath("wlcg\\.groups", pi)          → claim name containing a literal dot
//
// A string claim is returned unquoted; any other value as its JSON serialisation
// (realm_access.roles → ["a","b"]). Returns nullptr if any path segment is missing or a
// type mismatch occurs. The pointer stays valid for the life of the request's claims, so
// results from several calls can be held at once.
LIBRARY_API const char* authPayloadPath(const char* path, const IDAM_PLUGIN_INTERFACE* plugin_interface);

// Return the verified JWT claims as a JSON object string: the token payload as the issuer
// signed it, with every claim keeping its JSON type (numbers, booleans, arrays, objects).
// Returns "{}" when the request carries an empty claim set and nullptr when the plugin
// interface carries none. Valid for the life of the request's claims.
LIBRARY_API const char* authPayloadJSONString(const IDAM_PLUGIN_INTERFACE* plugin_interface);

// Return true if the claim at `path` contains `value` as a member.
// JSON-array claims (e.g. realm_access.roles) are tested for element membership;
// anything else is treated as a whitespace-delimited token list, which covers `scope`.
// `path` accepts the same syntax as authPayloadPath.
LIBRARY_API bool authPayloadContains(const char* path, const char* value, const IDAM_PLUGIN_INTERFACE* plugin_interface);

LIBRARY_API int findPluginIdByRequest(int request, const PLUGINLIST* plugin_list);
LIBRARY_API int findPluginIdByFormat(const char* format, const PLUGINLIST* plugin_list);
LIBRARY_API int findPluginIdByDevice(const char* device, const PLUGINLIST* plugin_list);
LIBRARY_API int findPluginRequestByFormat(const char* format, const PLUGINLIST* plugin_list);
LIBRARY_API int findPluginRequestByExtension(const char* extension, const PLUGINLIST* plugin_list);

LIBRARY_API int setReturnDataFloatArray(DATA_BLOCK* data_block, float* values, size_t rank,
                                        const size_t* shape, const char* description);
LIBRARY_API int setReturnDataDoubleArray(DATA_BLOCK* data_block, double* values, size_t rank,
                                        const size_t* shape, const char* description);
LIBRARY_API int setReturnDataIntArray(DATA_BLOCK* data_block, int* values, size_t rank, 
                                      const size_t* shape, const char* description);
LIBRARY_API int setReturnDataIShortArray(DATA_BLOCK* data_block, short* values, size_t rank, 
                                         const size_t* shape, const char* description);
LIBRARY_API int setReturnDataLongArray(DATA_BLOCK* data_block, long* values, size_t rank, 
                                      const size_t* shape, const char* description);
LIBRARY_API int setReturnDataUnsignedIntArray(DATA_BLOCK* data_block, unsigned int* values, size_t rank, 
                                              const size_t* shape, const char* description);
LIBRARY_API int setReturnDataUnsignedShortArray(DATA_BLOCK* data_block, unsigned short* values, size_t rank, 
                                                const size_t* shape, const char* description);
LIBRARY_API int setReturnDataUnsignedLongArray(DATA_BLOCK* data_block, unsigned long* values, size_t rank, 
                                               const size_t* shape, const char* description);
LIBRARY_API int setReturnDataUnsignedCharArray(DATA_BLOCK* data_block, unsigned char* values, size_t rank, 
                                               const size_t* shape, const char* description);

LIBRARY_API int setReturnDataCharScalar(DATA_BLOCK* data_block, char value, const char* description);
LIBRARY_API int setReturnDataShortScalar(DATA_BLOCK* data_block, short value, const char* description);
LIBRARY_API int setReturnDataIntScalar(DATA_BLOCK* data_block, int value, const char* description);
LIBRARY_API int setReturnDataLongScalar(DATA_BLOCK* data_block, long value, const char* description);
LIBRARY_API int setReturnDataFloatScalar(DATA_BLOCK* data_block, float value, const char* description);
LIBRARY_API int setReturnDataDoubleScalar(DATA_BLOCK* data_block, double value, const char* description);
LIBRARY_API int setReturnDataUnsignedCharScalar(DATA_BLOCK* data_block, unsigned char value,
                                                const char* description);
LIBRARY_API int setReturnDataUnsignedShortScalar(DATA_BLOCK* data_block, unsigned short value,
                                                 const char* description);
LIBRARY_API int setReturnDataUnsignedIntScalar(DATA_BLOCK* data_block, int value,
                                               const char* description);
LIBRARY_API int setReturnDataUnsignedLongScalar(DATA_BLOCK* data_block, unsigned long value,
                                                const char* description);

LIBRARY_API int setReturnDataString(DATA_BLOCK* data_block, const char* value, const char* description);
LIBRARY_API int setReturnData(DATA_BLOCK* data_block, void* value, size_t size, UDA_TYPE type, int rank, const int* shape, const char* description);

LIBRARY_API bool findStringValue(const NAMEVALUELIST* namevaluelist, const char** value, const char* name);
LIBRARY_API bool findValue(const NAMEVALUELIST* namevaluelist, const char* name);
LIBRARY_API bool findIntValue(const NAMEVALUELIST* namevaluelist, int* value, const char* name);
LIBRARY_API bool findLongIntValue(const NAMEVALUELIST* namevaluelist, long* value, const char* name);
LIBRARY_API bool findUnsignedLongValue(const NAMEVALUELIST* namevaluelist, unsigned long* value, const char* name);
LIBRARY_API bool findShortValue(const NAMEVALUELIST* namevaluelist, short* value, const char* name);
LIBRARY_API bool findCharValue(const NAMEVALUELIST* namevaluelist, char* value, const char* name);
LIBRARY_API bool findFloatValue(const NAMEVALUELIST* namevaluelist, float* values, const char* name);
LIBRARY_API bool findIntArray(const NAMEVALUELIST* namevaluelist, int** values, size_t* nvalues, const char* name);
LIBRARY_API bool findFloatArray(const NAMEVALUELIST* namevaluelist, float** values, size_t* nvalues, const char* name);
LIBRARY_API bool findDoubleArray(const NAMEVALUELIST* namevaluelist, double** values, size_t* nvalues, const char* name);

LIBRARY_API unsigned int bitEncodeSemanticVersionNumber(const char* version);

#define QUOTE_(X) #X
#define QUOTE(X) QUOTE_(X)
#define CONCAT_(X, Y) X##Y
#define CONCAT(X, Y) CONCAT_(X, Y)
#define UNIQUE_VAR(NAME) __func__##NAME##__

// Log through the host (see udaPluginLog()). The level is checked before the message is formatted.
#define UDA_PLUGIN_LOG(PLUGIN_INTERFACE, LEVEL, FMT, ...) \
do { if (udaPluginLogEnabled(PLUGIN_INTERFACE, LEVEL)) { \
    udaPluginLog(PLUGIN_INTERFACE, LEVEL, __FILE__, __LINE__, FMT, ##__VA_ARGS__); \
} } while (0)

#define UDA_PLUGIN_ADD_ERROR(PLUGIN_INTERFACE, CODE, MSG) \
    udaPluginAddError(PLUGIN_INTERFACE, UDA_CODE_ERROR_TYPE, __func__, CODE, MSG)

#define UDA_PLUGIN_ADD_SYS_ERROR(PLUGIN_INTERFACE, ERRNO, MSG) \
    udaPluginAddError(PLUGIN_INTERFACE, UDA_SYSTEM_ERROR_TYPE, __func__, ERRNO, MSG)

// Log, record and return CODE from the current function
#define UDA_PLUGIN_RAISE_ERROR_CODE(PLUGIN_INTERFACE, CODE, MSG) \
do { int uda_plugin_err_ = (CODE); \
    const char* uda_plugin_msg_ = (MSG); \
    UDA_PLUGIN_LOG(PLUGIN_INTERFACE, UDA_LOG_ERROR, "%s\n", uda_plugin_msg_); \
    udaPluginAddError(PLUGIN_INTERFACE, UDA_CODE_ERROR_TYPE, __func__, uda_plugin_err_, uda_plugin_msg_); \
    return uda_plugin_err_; } while (0)

#define UDA_PLUGIN_RAISE_ERROR(PLUGIN_INTERFACE, MSG) UDA_PLUGIN_RAISE_ERROR_CODE(PLUGIN_INTERFACE, 999, MSG)

#define UDA_PLUGIN_RAISE_ERROR_F(PLUGIN_INTERFACE, FMT, ...) \
do { char uda_plugin_fmsg_[STRING_LENGTH]; \
    snprintf(uda_plugin_fmsg_, STRING_LENGTH, FMT, ##__VA_ARGS__); \
    UDA_PLUGIN_RAISE_ERROR(PLUGIN_INTERFACE, uda_plugin_fmsg_); } while (0)

// Look up a required argument, raising an error from the current function if it is not given. TYPE names the
// lookup function: String, Int, LongInt, UnsignedLong, Short, Char or Float for find<TYPE>Value(), and Int, Float or
// Double for find<TYPE>Array(), which also sets n<VARIABLE> to the array length. For example:
//
//     const char* path = nullptr;
//     UDA_PLUGIN_FIND_REQUIRED_VALUE(plugin_interface, request->nameValueList, path, String);
#define UDA_PLUGIN_FIND_REQUIRED_VALUE(PLUGIN_INTERFACE, NAME_VALUE_LIST, VARIABLE, TYPE) \
do { if (!find##TYPE##Value(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))) { \
    UDA_PLUGIN_RAISE_ERROR(PLUGIN_INTERFACE, "Required argument '" QUOTE(VARIABLE) "' not given"); \
} } while (0)

#define UDA_PLUGIN_FIND_REQUIRED_ARRAY(PLUGIN_INTERFACE, NAME_VALUE_LIST, VARIABLE, TYPE) \
do { if (!find##TYPE##Array(&NAME_VALUE_LIST, &VARIABLE, CONCAT(&n, VARIABLE), QUOTE(VARIABLE))) { \
    UDA_PLUGIN_RAISE_ERROR(PLUGIN_INTERFACE, "Required argument '" QUOTE(VARIABLE) "' not given"); \
} } while (0)

//--------------------------------------------------------------------------------------------------------------------
// Deprecated error macros, kept for existing plugins until 3.0: new code should use the UDA_PLUGIN_* macros above.
//
// They don't name the plugin interface, so they record into library-global error state. For a plugin that links
// libuda_plugins_legacy (pkg-config uda-plugins, or uda_plugin(LEGACY_API ...)), the server collects that state after
// each call; otherwise they are not declared (UDA_NO_LEGACY_PLUGIN_API).
//
// Each is a plain { } block, as it always has been, so existing uses with or without a trailing semicolon compile.

#ifndef UDA_NO_GLOBAL_DIAGNOSTICS

#define RAISE_PLUGIN_ERROR_AND_EXIT(MSG, plugin_interface_ptr) \
{ int UNIQUE_VAR(err) = 999; \
UDA_LOG(UDA_LOG_ERROR, "%s\n", MSG); \
addIdamError(UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), MSG); \
concatUdaError(&plugin_interface_ptr->error_stack); \
return UNIQUE_VAR(err); }

#define RAISE_PLUGIN_ERROR(MSG) \
{ int UNIQUE_VAR(err) = 999; \
UDA_LOG(UDA_LOG_ERROR, "%s\n", MSG); \
addIdamError(UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), MSG); \
return UNIQUE_VAR(err); }

#define RAISE_PLUGIN_ERROR_F(MSG, FMT, ...) \
{ int UNIQUE_VAR(err) = 999; \
UDA_LOG(UDA_LOG_ERROR, FMT, __VA_ARGS__); \
addIdamError(UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), MSG); \
return UNIQUE_VAR(err); }

#define RAISE_PLUGIN_ERROR_AND_EXIT_F(plugin_interface_ptr, MSG, FMT, ...) \
{ int UNIQUE_VAR(err) = 999; \
UDA_LOG(UDA_LOG_ERROR, FMT, __VA_ARGS__); \
addIdamError(UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), MSG); \
concatUdaError(&plugin_interface_ptr->error_stack); \
return UNIQUE_VAR(err); }

#define RAISE_PLUGIN_ERROR_EX(MSG, CODE) \
{ int UNIQUE_VAR(err) = 999; \
UDA_LOG(UDA_LOG_ERROR, "%s", MSG); \
addIdamError(UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), MSG); \
CODE; \
return UNIQUE_VAR(err); }

#define FIND_REQUIRED_VALUE(NAME_VALUE_LIST, VARIABLE, TYPE) \
if (!find##TYPE##Value(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))) { \
    RAISE_PLUGIN_ERROR("Required argument '" QUOTE(VARIABLE) "' not given"); \
}

#define FIND_REQUIRED_ARRAY(NAME_VALUE_LIST, VARIABLE, TYPE) \
if (!find##TYPE##Array(&NAME_VALUE_LIST, &VARIABLE, CONCAT(&n, VARIABLE), QUOTE(VARIABLE))) { \
    RAISE_PLUGIN_ERROR("Required argument '" QUOTE(VARIABLE) "' not given"); \
}

#define FIND_REQUIRED_INT_VALUE(NAME_VALUE_LIST, VARIABLE)      FIND_REQUIRED_VALUE(NAME_VALUE_LIST, VARIABLE, Int)
#define FIND_REQUIRED_LONG_VALUE(NAME_VALUE_LIST, VARIABLE)      FIND_REQUIRED_VALUE(NAME_VALUE_LIST, VARIABLE, LongInt)
#define FIND_REQUIRED_UNSIGNED_LONG_VALUE(NAME_VALUE_LIST, VARIABLE)      FIND_REQUIRED_VALUE(NAME_VALUE_LIST, VARIABLE, UnsignedLong)
#define FIND_REQUIRED_SHORT_VALUE(NAME_VALUE_LIST, VARIABLE)    FIND_REQUIRED_VALUE(NAME_VALUE_LIST, VARIABLE, Short)
#define FIND_REQUIRED_CHAR_VALUE(NAME_VALUE_LIST, VARIABLE)     FIND_REQUIRED_VALUE(NAME_VALUE_LIST, VARIABLE, Char)
#define FIND_REQUIRED_FLOAT_VALUE(NAME_VALUE_LIST, VARIABLE)    FIND_REQUIRED_VALUE(NAME_VALUE_LIST, VARIABLE, Float)
#define FIND_REQUIRED_STRING_VALUE(NAME_VALUE_LIST, VARIABLE)   FIND_REQUIRED_VALUE(NAME_VALUE_LIST, VARIABLE, String)

#define FIND_REQUIRED_INT_ARRAY(NAME_VALUE_LIST, VARIABLE)      FIND_REQUIRED_ARRAY(NAME_VALUE_LIST, VARIABLE, Int)
#define FIND_REQUIRED_FLOAT_ARRAY(NAME_VALUE_LIST, VARIABLE)    FIND_REQUIRED_ARRAY(NAME_VALUE_LIST, VARIABLE, Float)
#define FIND_REQUIRED_DOUBLE_ARRAY(NAME_VALUE_LIST, VARIABLE)    FIND_REQUIRED_ARRAY(NAME_VALUE_LIST, VARIABLE, Double)

#endif // UDA_NO_GLOBAL_DIAGNOSTICS

#define FIND_INT_VALUE(NAME_VALUE_LIST, VARIABLE)       findIntValue(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))
#define FIND_LONG_VALUE(NAME_VALUE_LIST, VARIABLE)       findLongIntValue(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))
#define FIND_UNSIGNED_LONG_VALUE(NAME_VALUE_LIST, VARIABLE)       findUnsignedLongValue(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))
#define FIND_SHORT_VALUE(NAME_VALUE_LIST, VARIABLE)     findShortValue(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))
#define FIND_CHAR_VALUE(NAME_VALUE_LIST, VARIABLE)      findCharValue(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))
#define FIND_FLOAT_VALUE(NAME_VALUE_LIST, VARIABLE)     findFloatValue(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))
#define FIND_STRING_VALUE(NAME_VALUE_LIST, VARIABLE)    findStringValue(&NAME_VALUE_LIST, &VARIABLE, QUOTE(VARIABLE))

#define FIND_INT_ARRAY(NAME_VALUE_LIST, VARIABLE)       findIntArray(&NAME_VALUE_LIST, &VARIABLE, CONCAT(&n, VARIABLE), QUOTE(VARIABLE))
#define FIND_FLOAT_ARRAY(NAME_VALUE_LIST, VARIABLE)     findFloatArray(&NAME_VALUE_LIST, &VARIABLE, CONCAT(&n, VARIABLE), QUOTE(VARIABLE))
#define FIND_DOUBLE_ARRAY(NAME_VALUE_LIST, VARIABLE)     findDoubleArray(&NAME_VALUE_LIST, &VARIABLE, CONCAT(&n, VARIABLE), QUOTE(VARIABLE))

// Call another plugin; on failure the child's error records are kept and a context record is added after them
#define CALL_PLUGIN(PLUGIN_INTERFACE, FMT, ...) \
{ char UNIQUE_VAR(request)[1024]; \
snprintf(UNIQUE_VAR(request), 1024, FMT, __VA_ARGS__); \
UNIQUE_VAR(request)[1023] = '\0'; \
int UNIQUE_VAR(err) = udaCallPlugin(PLUGIN_INTERFACE, UNIQUE_VAR(request)); \
if (UNIQUE_VAR(err)) { \
    UDA_PLUGIN_LOG(PLUGIN_INTERFACE, UDA_LOG_ERROR, "Plugin call failed: %s\n", UNIQUE_VAR(request)); \
    udaPluginAddErrorF(PLUGIN_INTERFACE, UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), \
                       "Plugin call failed: %s", UNIQUE_VAR(request)); \
    return UNIQUE_VAR(err); \
} }

#ifdef __cplusplus
}
#endif

#endif // UDA_PLUGINS_UDAPLUGIN_H
