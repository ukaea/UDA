#include "udaPlugin.h"
#include "structures/struct.h"
#include "server/serverSubsetData.h"

#include <clientserver/makeRequestBlock.h>
#include <clientserver/stringUtils.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaTypes.h>
#include <version.h>

#include <algorithm>
#include <cstdarg>
#include <memory>
#include <type_traits>
#include <regex>
#include <string>
#include <cstring>

int initPlugin(const IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    // Historically set the log level of whichever logger this library was bound to. The host now owns logging
    // (interface version 2), so there is nothing to initialise; kept for source and binary compatibility.
    (void)plugin_interface;
    return 0;
}

template<typename T>
constexpr int get_uda_type()
{
    if (std::is_same<T, int>::value)
    {
        return UDA_TYPE_INT;
    }
    if (std::is_same<T, char>::value)
	{
		return UDA_TYPE_CHAR;
	}
    if (std::is_same<T, short>::value)
	{
		return UDA_TYPE_SHORT;
	}
    if (std::is_same<T, long>::value)
	{
		return UDA_TYPE_LONG;
	}
    if (std::is_same<T, float>::value)
    {
        return UDA_TYPE_FLOAT;
    }
    if (std::is_same<T, double>::value)
    {
        return UDA_TYPE_DOUBLE;
    }
    if (std::is_same<T, unsigned char>::value)
	{
		return UDA_TYPE_UNSIGNED_CHAR;
	}
    if (std::is_same<T, unsigned short>::value)
	{
		return UDA_TYPE_UNSIGNED_SHORT;
	}
    if (std::is_same<T, unsigned int>::value)
	{
		return UDA_TYPE_UNSIGNED_INT;
	}
    if (std::is_same<T, unsigned long>::value)
	{
		return UDA_TYPE_UNSIGNED_LONG;
    }

    return UDA_TYPE_UNDEFINED; 
}

template <typename T>
int setReturnDataArray(DATA_BLOCK* data_block, T* values, size_t rank, const size_t* shape,
                            const char* description)
{
    initDataBlock(data_block);

    if (description != nullptr) {
        strncpy(data_block->data_desc, description, STRING_LENGTH);
        data_block->data_desc[STRING_LENGTH - 1] = '\0';
    }

    data_block->rank = static_cast<int>(rank);
    data_block->dims = reinterpret_cast<DIMS*>(malloc(rank * sizeof(DIMS)));

    size_t len = 1;

    for (size_t i = 0; i < rank; ++i) {
        initDimBlock(&data_block->dims[i]);

        data_block->dims[i].data_type = UDA_TYPE_UNSIGNED_INT;
        data_block->dims[i].dim_n = static_cast<int>(shape[i]);
        data_block->dims[i].compressed = 1;
        data_block->dims[i].dim0 = 0.0;
        data_block->dims[i].diff = 1.0;
        data_block->dims[i].method = 0;

        len *= shape[i];
    }

    auto data = reinterpret_cast<T*>(malloc(len * sizeof(T)));
    memcpy(data, values, len * sizeof(T));

    data_block->data_type = get_uda_type<T>();
    data_block->data = reinterpret_cast<char *>(data);
    data_block->data_n = static_cast<int>(len);

    return 0;
}

int setReturnDataFloatArray(DATA_BLOCK* data_block, float* values, size_t rank, const size_t* shape,
                            const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

int setReturnDataDoubleArray(DATA_BLOCK* data_block, double* values, size_t rank, const size_t* shape,
                             const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

int setReturnDataIntArray(DATA_BLOCK* data_block, int* values, size_t rank, 
                          const size_t* shape, const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

int setReturnDataIShortArray(DATA_BLOCK* data_block, short* values, size_t rank, 
                          const size_t* shape, const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

int setReturnDataLongArray(DATA_BLOCK* data_block, long* values, size_t rank, 
                          const size_t* shape, const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

int setReturnDataUnsignedIntArray(DATA_BLOCK* data_block, unsigned int* values, size_t rank, 
                          const size_t* shape, const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

int setReturnDataUnsignedShortArray(DATA_BLOCK* data_block, unsigned short* values, size_t rank, 
                          const size_t* shape, const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

int setReturnDataUnsignedLongArray(DATA_BLOCK* data_block, unsigned long* values, size_t rank, 
                          const size_t* shape, const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

int setReturnDataUnsignedCharArray(DATA_BLOCK* data_block, unsigned char* values, size_t rank, 
                          const size_t* shape, const char* description)
{
    return setReturnDataArray(data_block, values, rank, shape, description);
}

template<typename T>
int setReturnDataScalar(DATA_BLOCK* data_block, T value, const char* description)
{
    initDataBlock(data_block);

    auto data = reinterpret_cast<T*>(malloc(sizeof(T)));
    data[0] = value;

    if (description != nullptr) {
        strncpy(data_block->data_desc, description, STRING_LENGTH);
        data_block->data_desc[STRING_LENGTH - 1] = '\0';
    }

    data_block->rank = 0;
    data_block->data_type = get_uda_type<T>();
    data_block->data = reinterpret_cast<char *>(data);
    data_block->data_n = 1;

    return 0;
}

int setReturnDataCharScalar(DATA_BLOCK* data_block, char value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataUnsignedCharScalar(DATA_BLOCK* data_block, unsigned char value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataDoubleScalar(DATA_BLOCK* data_block, double value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataFloatScalar(DATA_BLOCK* data_block, float value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataIntScalar(DATA_BLOCK* data_block, int value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataUnsignedIntScalar(DATA_BLOCK* data_block, unsigned int value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataLongScalar(DATA_BLOCK* data_block, long value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataUnsignedLongScalar(DATA_BLOCK* data_block, unsigned long value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataShortScalar(DATA_BLOCK* data_block, short value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataUnsignedShortScalar(DATA_BLOCK* data_block, unsigned short value, const char* description)
{
    return setReturnDataScalar(data_block, value, description);
}

int setReturnDataString(DATA_BLOCK* data_block, const char* value, const char* description)
{
    initDataBlock(data_block);

    data_block->data_type = UDA_TYPE_STRING;
    data_block->data = strdup(value);

    data_block->rank = 1;
    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));

    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    if (description != nullptr) {
        strncpy(data_block->data_desc, description, STRING_LENGTH);
        data_block->data_desc[STRING_LENGTH - 1] = '\0';
    }

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = (int)strlen(value) + 1;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    data_block->data_n = data_block->dims[0].dim_n;

    return 0;
}

int setReturnData(DATA_BLOCK* data_block, void* value, size_t size, UDA_TYPE type, int rank, const int* shape, const char* description)
{
    initDataBlock(data_block);

    data_block->data_type = type;
    data_block->data = (char*)malloc(size);

    memcpy(data_block->data, value, size);

    data_block->rank = rank;
    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));

    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    if (description != nullptr) {
        strncpy(data_block->data_desc, description, STRING_LENGTH);
        data_block->data_desc[STRING_LENGTH - 1] = '\0';
    }

    for (unsigned int i = 0; i < data_block->rank; i++) {
        data_block->dims[i].data_type = UDA_TYPE_UNSIGNED_INT;
        data_block->dims[i].dim_n = shape[i];
        data_block->dims[i].compressed = 1;
        data_block->dims[i].dim0 = 0.0;
        data_block->dims[i].diff = 1.0;
        data_block->dims[i].method = 0;
    }

    data_block->data_n = data_block->dims[0].dim_n;

    return 0;
}

/**
 * Find the Plugin identity: return the reference id or -1 if not found.
 * @param request
 * @param plugin_list
 * @return
 */
int findPluginIdByRequest(int request, const PLUGINLIST* plugin_list)
{
    for (int i = 0; i < plugin_list->count; i++) {
        if (plugin_list->plugin[i].request == request) return i;
    }
    return -1;
}

/**
 * Find the Plugin identity: return the reference id or -1 if not found.
 * @param format
 * @param plugin_list
 * @return
 */
int findPluginIdByFormat(const char* format, const PLUGINLIST* plugin_list)
{
    for (int i = 0; i < plugin_list->count; i++) {
        if (STR_IEQUALS(plugin_list->plugin[i].format, format)) return i;
    }
    return -1;
}

/**
 * Find the Plugin identity: return the reference id or -1 if not found.
 * @param device
 * @param plugin_list
 * @return
 */
int findPluginIdByDevice(const char* device, const PLUGINLIST* plugin_list)
{
    for (int i = 0; i < plugin_list->count; i++) {
        if (plugin_list->plugin[i].plugin_class == UDA_PLUGIN_CLASS_DEVICE && STR_IEQUALS(plugin_list->plugin[i].format, device)) {
            return i;
        }
    }
    return -1;
}

/**
 * Find the Plugin Request: return the request or REQUEST_READ_UNKNOWN if not found.
 * @param format
 * @param plugin_list
 * @return
 */
int findPluginRequestByFormat(const char* format, const PLUGINLIST* plugin_list)
{
    for (int i = 0; i < plugin_list->count; i++) {
        if (STR_IEQUALS(plugin_list->plugin[i].format, format)) {
            return plugin_list->plugin[i].request;
        }
    }
    return REQUEST_READ_UNKNOWN;
}

/**
 * Find the Plugin Request: return the request or REQUEST_READ_UNKNOWN if not found.
 * @param extension
 * @param plugin_list
 * @return
 */
int findPluginRequestByExtension(const char* extension, const PLUGINLIST* plugin_list)
{
    for (int i = 0; i < plugin_list->count; i++) {
        if (STR_IEQUALS(plugin_list->plugin[i].extension, extension)) {
            return plugin_list->plugin[i].request;
        }
    }
    return REQUEST_READ_UNKNOWN;
}

/**
 * Look for an argument with the given name in the provided NAMEVALUELIST and return it's associated value.
 *
 * If the argument is found the value associated with the argument is provided via the value parameter and the function
 * returns 1. Otherwise value is set to nullptr and the function returns 0.
 * @param namevaluelist
 * @param value
 * @param name
 * @return
 */
bool findStringValue(const NAMEVALUELIST* namevaluelist, const char** value, const char* name)
{
    char** names = SplitString(name, "|");
    *value = nullptr;

    bool found = 0;
    for (int i = 0; i < namevaluelist->pairCount; i++) {
        size_t n;
        for (n = 0; names[n] != nullptr; ++n) {
            if (STR_IEQUALS(namevaluelist->nameValue[i].name, names[n])) {
                *value = namevaluelist->nameValue[i].value;
                found = 1;
                break;
            }
        }
    }

    FreeSplitStringTokens(&names);
    return found;
}

/**
 * Look for an argument with the given name in the provided NAMEVALUELIST and return it's associate value as an integer.
 *
 * If the argument is found the value associated with the argument is provided via the value parameter and the function
 * returns 1. Otherwise value is not set and the function returns 0.
 * @param namevaluelist
 * @param value
 * @param name
 * @return
 */
bool findIntValue(const NAMEVALUELIST* namevaluelist, int* value, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        *value = atoi(str);
    }
    return found;
}

/**
 * Look for an argument with the given name in the provided NAMEVALUELIST and return it's associate value as a long integer.
 *
 * If the argument is found the value associated with the argument is provided via the value parameter and the function
 * returns 1. Otherwise value is not set and the function returns 0.
 * @param namevaluelist
 * @param value
 * @param name
 * @return
 */
bool findLongIntValue(const NAMEVALUELIST* namevaluelist, long* value, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        *value = atol(str);
    }
    return found;
}

/**
 * Look for an argument with the given name in the provided NAMEVALUELIST and return it's associate value as an
 *  unsigned long integer.
 *
 * If the argument is found the value associated with the argument is provided via the value parameter and the function
 * returns 1. Otherwise value is not set and the function returns 0.
 * @param namevaluelist
 * @param value
 * @param name
 * @return
 */
bool findUnsignedLongValue(const NAMEVALUELIST* namevaluelist, unsigned long* value, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        if (std::strchr(str, '-') != nullptr) {
            // No plugin interface here to report through, so a negative value is treated as not supplied (the
            // legacy RAISE_PLUGIN_ERROR used here returned 999, i.e. "found", without setting the value)
            return false;
        }
        *value = std::strtoul(str, nullptr, 10);
    }
    return found;
}

/**
 * Look for an argument with the given name in the provided NAMEVALUELIST and return it's associate value as a short.
 *
 * If the argument is found the value associated with the argument is provided via the value parameter and the function
 * returns 1. Otherwise value is not set and the function returns 0.
 * @param namevaluelist
 * @param value
 * @param name
 * @return
 */
bool findShortValue(const NAMEVALUELIST* namevaluelist, short* value, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        *value = (short)atoi(str);
    }
    return found;
}

/**
 * Look for an argument with the given name in the provided NAMEVALUELIST and return it's associate value as a short.
 *
 * If the argument is found the value associated with the argument is provided via the value parameter and the function
 * returns 1. Otherwise value is not set and the function returns 0.
 * @param namevaluelist
 * @param value
 * @param name
 * @return
 */
bool findCharValue(const NAMEVALUELIST* namevaluelist, char* value, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        *value = (char)atoi(str);
    }
    return found;
}

/**
 * Look for an argument with the given name in the provided NAMEVALUELIST and return it's associate value as a float.
 *
 * If the argument is found the value associated with the argument is provided via the value parameter and the function
 * returns 1. Otherwise value is not set and the function returns 0.
 * @param namevaluelist
 * @param value
 * @param name
 * @return
 */
bool findFloatValue(const NAMEVALUELIST* namevaluelist, float* value, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        *value = strtof(str, nullptr);
    }
    return found;
}

bool findIntArray(const NAMEVALUELIST* namevaluelist, int** values, size_t* nvalues, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        char** tokens = SplitString(str, ";");
        size_t n;
        size_t num_tokens = 0;
        for (n = 0; tokens[n] != nullptr; ++n) {
            ++num_tokens;
        }
        *values = (int*)calloc(num_tokens, sizeof(int));
        for (n = 0; tokens[n] != nullptr; ++n) {
            (*values)[n] = (int)strtol(tokens[n], nullptr, 10);
        }
        FreeSplitStringTokens(&tokens);
        *nvalues = num_tokens;
    }
    return found;
}

bool findFloatArray(const NAMEVALUELIST* namevaluelist, float** values, size_t* nvalues, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        char** tokens = SplitString(str, ";");
        size_t n;
        size_t num_tokens = 0;
        for (n = 0; tokens[n] != nullptr; ++n) {
            ++num_tokens;
        }
        *values = (float*)calloc(num_tokens, sizeof(float));
        for (n = 0; tokens[n] != nullptr; ++n) {
            (*values)[n] = strtof(tokens[n], nullptr);
        }
        FreeSplitStringTokens(&tokens);
        *nvalues = num_tokens;
    }
    return found;
}

bool findDoubleArray(const NAMEVALUELIST* namevaluelist, double** values, size_t* nvalues, const char* name)
{
    const char* str;
    bool found = findStringValue(namevaluelist, &str, name);
    if (found) {
        char** tokens = SplitString(str, ";");
        size_t n;
        size_t num_tokens = 0;
        for (n = 0; tokens[n] != nullptr; ++n) {
            ++num_tokens;
        }
        *values = (double*)calloc(num_tokens, sizeof(double));
        for (n = 0; tokens[n] != nullptr; ++n) {
            (*values)[n] = strtod(tokens[n], nullptr);
        }
        FreeSplitStringTokens(&tokens);
        *nvalues = num_tokens;
    }
    return found;
}

bool findValue(const NAMEVALUELIST* namevaluelist, const char* name)
{
    char** names = SplitString(name, "|");

    bool found = false;
    for (int i = 0; i < namevaluelist->pairCount; i++) {
        size_t n = 0;
        while (names[n] != nullptr) {
            if (STR_IEQUALS(namevaluelist->nameValue[i].name, names[n])) {
                found = 1;
                break;
            }
            ++n;
        }
    }

    FreeSplitStringTokens(&names);
    return found;
}

int udaPluginAddError(IDAM_PLUGIN_INTERFACE* plugin_interface, int type, const char* location, int code,
                      const char* msg)
{
    if (plugin_interface == nullptr) {
        return -1;
    }
    return udaAddErrorToStack(&plugin_interface->error_stack, type, location, code, msg);
}

int udaPluginAddErrorF(IDAM_PLUGIN_INTERFACE* plugin_interface, int type, const char* location, int code,
                       const char* fmt, ...)
{
    char msg[STRING_LENGTH];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, STRING_LENGTH, fmt, args);
    va_end(args);
    return udaPluginAddError(plugin_interface, type, location, code, msg);
}

namespace {

// A context that only logs: through the host's sink, when the host gave this plugin interface version 2 or later
UDA_DIAGNOSTICS plugin_log_diagnostics(const IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    UDA_DIAGNOSTICS diag = {};
    diag.log_level = UDA_LOG_NONE;
    if (plugin_interface != nullptr && plugin_interface->interfaceVersion >= 2) {
        diag.log_function = plugin_interface->log_function;
        diag.log_context = plugin_interface->log_context;
        diag.log_level = plugin_interface->log_level;
    }
    return diag;
}

} // namespace

bool udaPluginLogEnabled(const IDAM_PLUGIN_INTERFACE* plugin_interface, int level)
{
    UDA_DIAGNOSTICS diag = plugin_log_diagnostics(plugin_interface);
    return udaDiagLogEnabled(&diag, level);
}

void udaPluginLog(const IDAM_PLUGIN_INTERFACE* plugin_interface, int level, const char* file, int line,
                  const char* fmt, ...)
{
    UDA_DIAGNOSTICS diag = plugin_log_diagnostics(plugin_interface);
    va_list args;
    va_start(args, fmt);
    udaDiagLogV(&diag, level, file, line, fmt, args);
    va_end(args);
}

UDA_DIAGNOSTICS udaPluginDiagnostics(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    UDA_DIAGNOSTICS diag = plugin_log_diagnostics(plugin_interface);
    if (plugin_interface != nullptr) {
        diag.error_function = udaErrorStackSink;
        diag.error_context = &plugin_interface->error_stack;
    }
    return diag;
}

//--------------------------------------------------------------------------------------------------------------------
// Calling another plugin

namespace {

// Logging context for a nested call: forwards to the caller's sink, identifying the called plugin.
// Lives on udaCallPlugin()'s stack, so is valid for exactly the duration of the call.
struct NestedLogContext {
    UDA_LOG_SINK_FUNCTION caller_function;
    void* caller_context;
    const char* plugin_name;
};

void nested_log(void* context, int level, const char* file, int line, const char* message)
{
    auto nested = static_cast<NestedLogContext*>(context);
    if (nested == nullptr || nested->caller_function == nullptr) {
        return;
    }
    std::string msg = std::string("[") + nested->plugin_name + "] " + (message != nullptr ? message : "");
    nested->caller_function(nested->caller_context, level, file, line, msg.c_str());
}

// Log an error and record it on the calling plugin's error stack
void add_call_error(IDAM_PLUGIN_INTERFACE* plugin_interface, int code, const std::string& msg)
{
    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "%s\n", msg.c_str());
    udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, "callPlugin", code, msg.c_str());
}

// Run a shared helper step with a diagnostics context that logs to the caller's log but collects errors on a scratch
// stack. The scratch records are passed to the caller only if the step fails, so a step that succeeds leaves the
// caller's error stack untouched.
template <typename Step>
int run_step(IDAM_PLUGIN_INTERFACE* plugin_interface, Step step)
{
    auto scratch = std::make_unique<UDA_ERROR_STACK>();     // On the heap: an error stack is tens of kB
    UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
    diag.error_context = scratch.get();

    int err = step(&diag);
    if (err != 0) {
        udaAppendErrorStack(&plugin_interface->error_stack, scratch.get());
    }
    return err;
}

// The registered plugin for a parsed request, or nullptr (with an error recorded) if there is none
const PLUGIN_DATA* find_plugin(IDAM_PLUGIN_INTERFACE* plugin_interface, REQUEST_DATA* request, const char* signal)
{
    const PLUGINLIST* plugin_list = plugin_interface->pluginList;

    request->request = findPluginRequestByFormat(request->format, plugin_list);
    if (request->request == REQUEST_READ_UNKNOWN) {
        add_call_error(plugin_interface, 999, std::string("Plugin not found for request: ") + signal);
        return nullptr;
    }

    int id = findPluginIdByRequest(request->request, plugin_list);
    if (id < 0 || plugin_list->plugin[id].idamPlugin == nullptr) {
        add_call_error(plugin_interface, 999, "Data Access is not available for this data request!");
        return nullptr;
    }
    return &plugin_list->plugin[id];
}

} // namespace

int udaCallPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* signal)
{
    if (plugin_interface == nullptr) {
        return 999;
    }
    if (plugin_interface->pluginList == nullptr || signal == nullptr) {
        add_call_error(plugin_interface, 999, "No plugin list or request available for the plugin call");
        return 999;
    }
    if (strlen(signal) >= MAXMETA) {
        add_call_error(plugin_interface, 999, "Plugin call request is too long");
        return 999;
    }

    // 1. Parse the request

    REQUEST_DATA request = *plugin_interface->request_data;
    request.source[0] = '\0';
    strcpy(request.signal, signal);

    int err = run_step(plugin_interface, [&](const UDA_DIAGNOSTICS* diag) {
        return udaMakeRequestData(diag, &request, *plugin_interface->pluginList, plugin_interface->environment);
    });
    if (err != 0) {
        udaPluginAddErrorF(plugin_interface, UDA_CODE_ERROR_TYPE, "callPlugin", err,
                           "Unable to parse plugin call request: %s", signal);
        return err;
    }

    // 2. Find the plugin, and the interface version to give it: never newer than the one this plugin was given

    const PLUGIN_DATA* plugin = find_plugin(plugin_interface, &request, signal);
    if (plugin == nullptr) {
        return 999;
    }
    int caller_version = plugin_interface->interfaceVersion >= 2 ? plugin_interface->interfaceVersion : 1;
    unsigned short version = udaNegotiatePluginInterfaceVersion(plugin, caller_version);
    if (version == 0) {
        char msg[STRING_LENGTH];
        snprintf(msg, STRING_LENGTH,
                 "Plugin %s is registered for interface version %d but this host supports up to version %d",
                 plugin->format, plugin->interfaceVersion, UDA_PLUGIN_INTERFACE_VERSION);
        add_call_error(plugin_interface, 999, msg);
        return 999;
    }

    // 3. Call it with a copy of this interface: the called plugin shares the data block, environment and log, but
    //    starts with an empty error stack so that only its own records are merged back

    auto child_interface = std::make_unique<IDAM_PLUGIN_INTERFACE>(*plugin_interface);   // On the heap: tens of kB
    child_interface->request_data = &request;
    child_interface->error_stack.nerrors = 0;
    child_interface->interfaceVersion = version;

    NestedLogContext nested_log_context = { plugin_interface->log_function, plugin_interface->log_context,
                                            plugin->format };
    if (version >= 2 && plugin_interface->log_function != nullptr) {
        child_interface->log_function = nested_log;
        child_interface->log_context = &nested_log_context;
    }

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "Calling plugin %s: %s\n", plugin->format, signal);

    err = plugin->idamPlugin(child_interface.get());

    if (err != 0) {
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "Plugin %s returned error %d for request: %s\n",
                       plugin->format, err, signal);
        // Guarantee the failure carries at least one record of its own
        udaEnsureErrorRecorded(&child_interface->error_stack, err, plugin->format);
    }
    // The called plugin's records first (the root cause), then any context the caller adds
    udaAppendErrorStack(&plugin_interface->error_stack, &child_interface->error_stack);
    if (err != 0) {
        return err;
    }

    // 4. Apply any subset given in the request to the returned data

    if (request.datasubset.nbound > 0) {
        ACTION action = {};
        initAction(&action);
        action.actionType = UDA_SUBSET_TYPE;
        action.subset = request.datasubset;
        err = run_step(plugin_interface, [&](const UDA_DIAGNOSTICS* diag) {
            return udaServerSubsetData(diag, child_interface->data_block, action, child_interface->logmalloclist);
        });
        if (err != 0) {
            add_call_error(plugin_interface, err, std::string("Subsetting failed for plugin call request: ") + signal);
            return err;
        }
    }

    return 0;
}

int callPlugin(const PLUGINLIST* pluginlist, const char* signal, const IDAM_PLUGIN_INTERFACE* old_plugin_interface)
{
    if (old_plugin_interface == nullptr) {
        return 999;
    }
    // The parent interface is always a writable host object (the child already writes to its data_block); the
    // const qualifier is historical. Errors from the child are merged into the parent's error_stack.
    auto plugin_interface = const_cast<IDAM_PLUGIN_INTERFACE*>(old_plugin_interface);
    if (pluginlist == old_plugin_interface->pluginList) {
        return udaCallPlugin(plugin_interface, signal);
    }
    // Caller supplied a different plugin list: honour it for this call only
    const PLUGINLIST* saved = plugin_interface->pluginList;
    plugin_interface->pluginList = pluginlist;
    int err = udaCallPlugin(plugin_interface, signal);
    plugin_interface->pluginList = saved;
    return err;
}
