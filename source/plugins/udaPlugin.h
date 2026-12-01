#ifndef UDA_PLUGINS_UDAPLUGIN_H
#define UDA_PLUGINS_UDAPLUGIN_H

#include <stdbool.h>

#include <clientserver/udaStructs.h>
#include <logging/logging.h>
#include <clientserver/errorLog.h>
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

// Prototypes

LIBRARY_API int callPlugin(const PLUGINLIST* pluginlist, const char* request, const IDAM_PLUGIN_INTERFACE* old_plugin_interface);

IDAM_PLUGIN_INTERFACE* udaCreatePluginInterface(const char* request);
void udaFreePluginInterface(IDAM_PLUGIN_INTERFACE* plugin_interface);

LIBRARY_API const char* authPayloadValue(const char* key, const IDAM_PLUGIN_INTERFACE* plugin_interface);

// Navigate a claim path into the verified JWT payload. See authentication/claim_access.h
// for the path syntax — the same syntax is used by UDA_SERVER_OIDC_REQUIRED_CLAIMS.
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
UDA_LOG(UDA_LOG_ERROR, "%s\n", FMT, __VA_ARGS__); \
addIdamError(UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), MSG); \
return UNIQUE_VAR(err); }

#define RAISE_PLUGIN_ERROR_AND_EXIT_F(plugin_interface_ptr, MSG, FMT, ...) \
{ int UNIQUE_VAR(err) = 999; \
UDA_LOG(UDA_LOG_ERROR, "%s\n", FMT, __VA_ARGS__); \
addIdamError(UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), MSG); \
concatUdaError(&plugin_interface_ptr->error_stack); \
return UNIQUE_VAR(err); }

#define RAISE_PLUGIN_ERROR_EX(MSG, CODE) \
int UNIQUE_VAR(err) = 999; \
UDA_LOG(UDA_LOG_ERROR, "%s", MSG); \
addIdamError(UDA_CODE_ERROR_TYPE, __func__, UNIQUE_VAR(err), MSG); \
CODE; \
return UNIQUE_VAR(err);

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

#define CALL_PLUGIN(PLUGIN_INTERFACE, FMT, ...) \
{ char UNIQUE_VAR(request)[1024]; \
snprintf(UNIQUE_VAR(request), 1024, FMT, __VA_ARGS__); \
UNIQUE_VAR(request)[1023] = '\0'; \
int UNIQUE_VAR(err) = callPlugin(PLUGIN_INTERFACE->pluginList, UNIQUE_VAR(request), PLUGIN_INTERFACE); \
if (UNIQUE_VAR(err)) { \
    RAISE_PLUGIN_ERROR("Plugin call failed"); \
} }

#ifdef __cplusplus
}
#endif

#endif // UDA_PLUGINS_UDAPLUGIN_H
