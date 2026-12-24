#include "udaPlugin.h"
#include "structures/struct.h"
#include "server/serverSubsetData.h"

#include <clientserver/makeRequestBlock.h>
#include <clientserver/stringUtils.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaTypes.h>
#include <version.h>

#include <algorithm>
#include <climits>
#include <cstdarg>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <type_traits>
#include <unordered_map>
#include <regex>
#include <string>
#include <cstring>
#include <server/pluginLoaderCore.h>
#include <nlohmann/json.hpp>

#include "authentication/claim_access.h"
#include "authentication/claims.h"
#include "plugins/legacy/legacyPluginHooks.h"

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

// Record an error of a helper that is not given the plugin interface with the plugin now running on this thread, if any
static int raise_helper_error(const char* helper, const char* msg);

int setReturnData(DATA_BLOCK* data_block, void* value, size_t size, UDA_TYPE type, int rank, const int* shape, const char* description)
{
    initDataBlock(data_block);

    // The number of elements: a scalar is one, except a string, which is its characters
    const bool text = rank == 0 && type == UDA_TYPE_STRING;
    if (rank < 0 || (text && size > INT_MAX)) {
        return raise_helper_error(__func__, "the rank is negative, or the string is too long");
    }
    long long count = text ? static_cast<long long>(size) : 1;
    for (int i = 0; i < rank; i++) {
        count *= shape[i];
        if (shape[i] < 0 || count > INT_MAX) {
            return raise_helper_error(__func__, "the shape has a negative extent, or more elements than a data block can describe");
        }
    }

    const size_t element = getSizeOf(type);    // 0 for a type of no fixed size
    if (element != 0 && static_cast<size_t>(count) > size / element) {
        return raise_helper_error(__func__, "the size in bytes is smaller than the rank and shape need");
    }
    if (element != 0 && rank == 0 && !text && size > element) {
        return raise_helper_error(__func__, "the size is larger than one element, but the rank is 0: give the rank and shape of an array");
    }

    data_block->data_type = type;
    data_block->data = (char*)malloc(size);

    memcpy(data_block->data, value, size);

    data_block->rank = rank;
    data_block->dims = rank > 0 ? (DIMS*)malloc(data_block->rank * sizeof(DIMS)) : nullptr;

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

    data_block->data_n = static_cast<int>(count);

    return 0;
}


namespace {

// The interface the host is passing to the plugin now running on this thread. Only an interface the host built is
// full-size, so only that one may have its version 2 fields read when its version is 1; an interface a plugin builds
// itself is never looked at beyond comparing its address with this.
struct ActiveHostInterface {
    const IDAM_PLUGIN_INTERFACE* interface = nullptr;
    bool warned = false;    // this invocation has already been through the warning below
};
thread_local ActiveHostInterface active_host_interface;

} // namespace

static int raise_helper_error(const char* helper, const char* msg)
{
    if (active_host_interface.interface != nullptr) {
        // The interface is the plugin's to write to: only the pointer kept here is const
        udaPluginAddError(const_cast<IDAM_PLUGIN_INTERFACE*>(active_host_interface.interface), UDA_CODE_ERROR_TYPE, helper,
                          999, msg);
    }
    return 999;
}

namespace {

std::mutex& warned_mutex()
{
    static std::mutex mutex;
    return mutex;
}

std::set<std::string>& warned_plugins()
{
    static std::set<std::string> warned;
    return warned;
}

// A plugin called with interface version 1 (registered as 1 in udaPlugins.conf, or built without INTERFACE_VERSION 2 in
// uda_plugin()) that uses the plugin logging or claims API gets nothing from it. Say so, once per plugin, through the
// host's own sink. Only for the interface the host is passing to this plugin (see ActiveHostInterface): it carries the
// sink whatever version was negotiated. The library's own logging on the plugin's behalf (CALL_PLUGIN, the path
// helpers) goes through the same API and raises it too, so the text says "or the library on its behalf".
void warn_version_1_plugin(const IDAM_PLUGIN_INTERFACE* plugin_interface, const char* api)
{
    if (plugin_interface == nullptr || plugin_interface != active_host_interface.interface ||
        active_host_interface.warned || plugin_interface->interfaceVersion >= 2) {
        return;
    }
    active_host_interface.warned = true;    // the rest of this invocation takes only the check above
    if (plugin_interface->log_function == nullptr || plugin_interface->request_data == nullptr) {
        return;
    }

    std::string name;
    if (plugin_interface->pluginList != nullptr) {
        const int id = findPluginIdByRequest(plugin_interface->request_data->request, plugin_interface->pluginList);
        if (id >= 0) {
            name = plugin_interface->pluginList->plugin[id].format;
        }
    }
    if (name.empty()) {
        name = "request " + std::to_string(plugin_interface->request_data->request);
    }

    {
        std::lock_guard<std::mutex> lock(warned_mutex());
        if (!warned_plugins().insert(name).second) {
            return;
        }
    }

    // The plugin cannot tell from here whether it was built for version 1 or only registered as version 1, so say what
    // each means. The commonest case is an upgraded site that kept its 2.9.3 udaPlugins.conf: the plugin is already
    // built for version 2 and only its registry entry is out of date.
    const std::string message =
        "plugin " + name + " is being called with interface version 1, but it (or the library on its behalf) uses " + api +
        ", which needs version 2 and has no effect under version 1. If the plugin was built for version 2, set the interface "
        "version (sixth field) of its entry in udaPlugins.conf to 2; if it was built for version 1, rebuild it with INTERFACE_VERSION 2 in "
        "uda_plugin() and register it as version 2";
    plugin_interface->log_function(plugin_interface->log_context, UDA_LOG_WARN, __FILE__, __LINE__, message.c_str());
}

} // namespace

namespace {

// The verified claims for this request, or nullptr if this invocation path carries no
// authenticated token.
const uda::authentication::PayloadType* claims_of(const IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    // auth_payload exists from interface version 2; a version-1 struct ends before it.
    if (plugin_interface && plugin_interface->interfaceVersion < 2) {
        warn_version_1_plugin(plugin_interface, "the plugin claims API");
    }
    if (!plugin_interface || plugin_interface->interfaceVersion < 2 || !plugin_interface->auth_payload) {
        return nullptr;
    }
    return plugin_interface->auth_payload->auth_payload;
}

// Text returned to plugins through the C API. Each distinct question (a claim path, or the
// whole payload) keeps its own entry, so a pointer handed out stays valid for the life of
// the claims it came from: a plugin can hold the subject while it asks for the roles.
// The cache is dropped when it is asked about a different set of claims. The UDA server
// verifies one token per process, so in practice that never happens after the first call.
//
// The server is single-threaded, but a plugin may ask from threads of its own, so get() is serialised. The mutex is
// not a thread_local cache: that would end a pointer's life with its thread.
class ClaimTextCache {
public:
    const char* get(const uda::authentication::PayloadType* claims, const std::string& key,
                    const std::function<std::string()>& make)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (claims != owner_) {
            entries_.clear();
            owner_ = claims;
        }
        auto it = entries_.find(key);
        if (it == entries_.end()) {
            it = entries_.emplace(key, make()).first; // node-based: other entries do not move
        }
        return it->second.c_str();
    }

private:
    std::mutex mutex_;
    const uda::authentication::PayloadType* owner_ = nullptr;
    std::unordered_map<std::string, std::string> entries_;
};

ClaimTextCache& claim_text_cache()
{
    static ClaimTextCache cache;
    return cache;
}

// Key for the whole-payload entry. Claim paths cannot start with a NUL, so this cannot
// collide with one.
const std::string WHOLE_PAYLOAD_KEY{"\0payload", 8};

} // anonymous namespace

/**
 * Find the value of a top-level claim in the auth payload.
 * @param key the name of the claim (not a path: dots are part of the name)
 * @param plugin_interface the plugin interface
 * @return the claim as text (a string unquoted, anything else as JSON), or nullptr if absent.
 *         Valid for as long as the request's claims.
 */
const char* authPayloadValue(const char* key, const IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const auto* payload = claims_of(plugin_interface);
    if (!payload || !key || !payload->is_object()) {
        return nullptr;
    }
    const auto it = payload->find(key);
    if (it == payload->end()) {
        return nullptr;
    }
    if (it->is_string()) {
        return it->get_ref<const std::string&>().c_str(); // lives in the claims themselves
    }
    // Escape the dots so this key cannot collide with the cache entry for a path.
    std::string cache_key;
    for (const char* c = key; *c; ++c) {
        if (*c == '.' || *c == '\\') cache_key += '\\';
        cache_key += *c;
    }
    return claim_text_cache().get(payload, cache_key, [&] {
        return uda::authentication::claim_to_string(*it);
    });
}

const char* authPayloadJSONString(const IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const auto* payload = claims_of(plugin_interface);
    if (!payload) {
        return nullptr;
    }
    // The claims exactly as the issuer signed them, types included.
    return claim_text_cache().get(payload, WHOLE_PAYLOAD_KEY, [&] {
        const auto& claims = payload->is_object() ? *payload : uda::authentication::no_claims();
        return claims.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    });
}

const char* authPayloadPath(const char* path, const IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const auto* payload = claims_of(plugin_interface);
    if (!payload || !path || !path[0]) {
        return nullptr;
    }
    const nlohmann::json* value = uda::authentication::find_claim(*payload, path);
    if (value == nullptr) {
        return nullptr;
    }
    if (value->is_string()) {
        return value->get_ref<const std::string&>().c_str();
    }
    return claim_text_cache().get(payload, path, [&] {
        return uda::authentication::claim_to_string(*value);
    });
}

bool authPayloadContains(const char* key, const char* value,
                         const IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const auto* payload = claims_of(plugin_interface);
    if (!payload || !key || !value) {
        return false;
    }
    return uda::authentication::claim_contains(*payload, key, value);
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
    UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
    return udaDiagAddError(&diag, type, location, code, msg);
}

int udaPluginAddErrorF(IDAM_PLUGIN_INTERFACE* plugin_interface, int type, const char* location, int code,
                       const char* fmt, ...)
{
    char msg[STRING_LENGTH];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, STRING_LENGTH, fmt, args);
    va_end(args);
    UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
    return udaDiagAddError(&diag, type, location, code, msg);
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
    warn_version_1_plugin(plugin_interface, "the plugin logging API (directly or via UDA_PLUGIN_RAISE_ERROR, CALL_PLUGIN, ...)");
    UDA_DIAGNOSTICS diag = plugin_log_diagnostics(plugin_interface);
    return udaDiagLogEnabled(&diag, level);
}

void udaPluginLog(const IDAM_PLUGIN_INTERFACE* plugin_interface, int level, const char* file, int line,
                  const char* fmt, ...)
{
    warn_version_1_plugin(plugin_interface, "the plugin logging API (directly or via UDA_PLUGIN_RAISE_ERROR, CALL_PLUGIN, ...)");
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
// Lives on call_plugin()'s stack, so is valid for exactly the duration of the call.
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
    auto scratch = std::make_unique<UDA_ERROR_STACK>();
    UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
    diag.error_context = scratch.get();

    int err = step(&diag);
    if (err != 0) {
        udaAppendErrorStack(&plugin_interface->error_stack, scratch.get());
    }
    return err;
}

// Diagnostics for loading a plugin at its first use (lazy loading). Like udaPluginDiagnostics(), but a plugin of
// interface version 1 gets the host's log sink too, if its interface has one: the interface structure is always the
// full-size one (the host's, or a copy zero-filled past what the caller's version holds), and the reason a library
// would not load (its path and the dlerror() text) must reach the server log whatever version the caller is.
UDA_DIAGNOSTICS load_diagnostics(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
    // log_level must be a valid level: a cheap check that the fields were set, for an interface built without them
    if (diag.log_function == nullptr && plugin_interface != nullptr && plugin_interface->log_function != nullptr &&
        plugin_interface->log_level >= 0 && plugin_interface->log_level <= UDA_LOG_NONE) {
        diag.log_function = plugin_interface->log_function;
        diag.log_context = plugin_interface->log_context;
        diag.log_level = plugin_interface->log_level;
    }
    return diag;
}

// True for a registered external plugin that has no callable entry point: one whose library or symbol did not load
bool is_unloadable(const PLUGIN_DATA* plugin)
{
    return udaIsExternalLoadable(plugin) && plugin->idamPlugin == nullptr;
}

// The registered plugin for a parsed request, or nullptr (with an error recorded) if there is none
const PLUGIN_DATA* find_plugin(IDAM_PLUGIN_INTERFACE* plugin_interface, const PLUGINLIST* plugin_list,
                               REQUEST_DATA* request, const char* signal)
{
    request->request = findPluginRequestByFormat(request->format, plugin_list);
    if (request->request == REQUEST_READ_UNKNOWN) {
        add_call_error(plugin_interface, 999, std::string("Plugin not found for request: ") + signal);
        return nullptr;
    }

    int id = findPluginIdByRequest(request->request, plugin_list);
    if (id >= 0) {
        // Lazy loading (UDA_PLUGIN_LAZY_LOAD): this may be the plugin's first use. The list does not move after
        // initialisation, so the entry (and any pointer to it already held up the call chain) stays valid.
        UDA_DIAGNOSTICS diag = load_diagnostics(plugin_interface);
        if (udaEnsurePluginLoadedAt(&const_cast<PLUGINLIST*>(plugin_list)->plugin[id], &diag, "callPlugin") != 0) {
            return nullptr;    // the reason is on the caller's error stack
        }
        if (is_unloadable(&plugin_list->plugin[id])) {
            // Failed before (at start, or at an earlier use): say so, as a data request for it does
            add_call_error(plugin_interface, 999, pluginLoadFailure(&plugin_list->plugin[id]));
            return nullptr;
        }
    }
    if (id < 0 || plugin_list->plugin[id].idamPlugin == nullptr) {
        add_call_error(plugin_interface, 999, "Data Access is not available for this data request!");
        return nullptr;
    }
    return &plugin_list->plugin[id];
}

// Deep copy of a name-value list (freeNameValueList frees each string and the array). False if out of memory, with
// nothing left allocated in the copy.
bool copy_name_values(const NAMEVALUELIST& from, NAMEVALUELIST* to)
{
    to->nameValue = static_cast<NAMEVALUE*>(calloc(from.pairCount, sizeof(NAMEVALUE)));
    if (to->nameValue == nullptr) {
        return false;
    }
    to->listSize = from.pairCount;
    for (int i = 0; i < from.pairCount; ++i) {
        const NAMEVALUE& src = from.nameValue[i];
        NAMEVALUE& dst = to->nameValue[i];
        to->pairCount = i + 1;
        if ((src.pair != nullptr && (dst.pair = strdup(src.pair)) == nullptr) ||
            (src.name != nullptr && (dst.name = strdup(src.name)) == nullptr) ||
            (src.value != nullptr && (dst.value = strdup(src.value)) == nullptr)) {
            freeNameValueList(to);
            return false;
        }
    }
    return true;
}

// Call the plugin for signal, looked up in plugin_list, on behalf of the plugin that was given plugin_interface
int call_plugin(IDAM_PLUGIN_INTERFACE* plugin_interface, const PLUGINLIST* plugin_list, const char* signal)
{
    if (plugin_interface == nullptr) {
        return 999;
    }
    if (plugin_list == nullptr || signal == nullptr) {
        add_call_error(plugin_interface, 999, "No plugin list or request available for the plugin call");
        return 999;
    }
    if (strlen(signal) >= MAXMETA) {
        add_call_error(plugin_interface, 999, "Plugin call request is too long");
        return 999;
    }

    // 1. Parse the request

    // The copy keeps the caller's environment of the request, but its name-value pairs are its own: sharing the
    // caller's list would make the parse write into the caller's storage. Freed on every return path.
    REQUEST_DATA request = *plugin_interface->request_data;
    const NAMEVALUELIST caller_pairs = request.nameValueList;
    request.nameValueList = NAMEVALUELIST{};
    request.source[0] = '\0';
    strcpy(request.signal, signal);
    struct FreeNameValues {
        NAMEVALUELIST* list;
        ~FreeNameValues() { freeNameValueList(list); }
    } free_name_values = {&request.nameValueList};

    int err = run_step(plugin_interface, [&](const UDA_DIAGNOSTICS* diag) {
        return udaMakeRequestData(diag, &request, *plugin_list, plugin_interface->environment);
    });
    if (err != 0) {
        udaPluginAddErrorF(plugin_interface, UDA_CODE_ERROR_TYPE, "callPlugin", err,
                           "Unable to parse plugin call request: %s", signal);
        return err;
    }

    // A call with no arguments of its own, such as "PLUGIN::get()", has always inherited the caller's pairs: keep
    // that, as a copy the child may not write through
    if (request.nameValueList.pairCount == 0 && caller_pairs.pairCount > 0 && caller_pairs.nameValue != nullptr) {
        if (!copy_name_values(caller_pairs, &request.nameValueList)) {
            add_call_error(plugin_interface, 999, "Unable to copy the name-value pairs for the plugin call");
            return 999;
        }
    }

    // 2. Find the plugin, and the interface version to give it: never newer than the one this plugin was given

    const PLUGIN_DATA* plugin = find_plugin(plugin_interface, plugin_list, &request, signal);
    if (plugin == nullptr) {
        return 999;
    }
    int caller_version = plugin_interface->interfaceVersion >= 2 ? plugin_interface->interfaceVersion : 1;
    unsigned short version = udaNegotiatePluginInterfaceVersion(plugin, caller_version);
    if (version == 0) {
        char msg[STRING_LENGTH];
        udaPluginVersionRefusal(plugin, msg, STRING_LENGTH);
        add_call_error(plugin_interface, 999, msg);
        return 999;
    }

    // 3. Call it with a copy of this interface: the called plugin shares the data block, environment and log, but
    //    starts with an empty error stack so that only its own records are merged back

    // Copy only what the caller's interface has: a plugin built before interface version 2 has a shorter struct
    auto child_interface = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    const size_t caller_size = caller_version >= 2 ? sizeof(IDAM_PLUGIN_INTERFACE)
                                                   : offsetof(IDAM_PLUGIN_INTERFACE, auth_payload);
    memcpy(child_interface.get(), plugin_interface, caller_size);
    child_interface->request_data = &request;
    child_interface->pluginList = plugin_list;
    child_interface->error_stack.nerrors = 0;
    child_interface->interfaceVersion = version;
    if (version < 2) {
        child_interface->auth_payload = nullptr;
        child_interface->log_function = nullptr;
        child_interface->log_context = nullptr;
        child_interface->log_level = UDA_LOG_NONE;
    }

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "Calling plugin %s: %s\n", plugin->format, signal);

    err = udaDispatchPlugin(plugin_interface, plugin, child_interface.get());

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

} // namespace

const IDAM_PLUGIN_INTERFACE* udaPluginSetHostInterface(const IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const IDAM_PLUGIN_INTERFACE* previous = active_host_interface.interface;
    active_host_interface.interface = plugin_interface;
    active_host_interface.warned = false;
    return previous;
}

void udaPluginResetVersionWarnings()
{
    std::lock_guard<std::mutex> lock(warned_mutex());
    warned_plugins().clear();
}

int udaDispatchPlugin(const IDAM_PLUGIN_INTERFACE* parent, const PLUGIN_DATA* plugin,
                      IDAM_PLUGIN_INTERFACE* child)
{
    if (plugin == nullptr || child == nullptr) {
        return 999;
    }

    // Lazy loading (UDA_PLUGIN_LAZY_LOAD): the plugin may not be loaded yet. A failure is on the parent's error stack.
    // (const_cast: the list is shared and never moves; loading changes only the entry's own fields.)
    if (plugin->idamPlugin == nullptr) {
        UDA_DIAGNOSTICS load_diag = load_diagnostics(const_cast<IDAM_PLUGIN_INTERFACE*>(parent));
        if (udaEnsurePluginLoadedAt(const_cast<PLUGIN_DATA*>(plugin), &load_diag, "udaDispatchPlugin") != 0) {
            return 999;
        }
    }
    if (plugin->idamPlugin == nullptr) {
        return 999;
    }

    // The caller's log, if its interface has one; the child's messages are labelled with the plugin's name
    NestedLogContext nested_log_context = {nullptr, nullptr, plugin->format};
    if (parent != nullptr && parent->interfaceVersion >= 2) {
        nested_log_context.caller_function = parent->log_function;
        nested_log_context.caller_context = parent->log_context;
    }
    const bool caller_logs = nested_log_context.caller_function != nullptr;
    const int log_level = parent != nullptr && parent->interfaceVersion >= 2 ? parent->log_level : UDA_LOG_NONE;
    if (caller_logs && child->interfaceVersion >= 2) {
        child->log_function = nested_log;
        child->log_context = &nested_log_context;
        child->log_level = log_level;
    }

    // A version 1 child never reads the log fields, but plugins it calls in turn may need the host's sink to log why a
    // library would not load (see load_diagnostics): pass it down the chain
    if (child->interfaceVersion < 2 && child->log_function == nullptr && parent != nullptr &&
        parent->log_function != nullptr) {
        child->log_function = parent->log_function;
        child->log_context = parent->log_context;
        child->log_level = parent->log_level;
    }

    // A plugin using the deprecated API reports through libuda_plugins_legacy: connect its log to the caller's
    // for the call and collect its errors after it, as the server does for the first plugin of a request
    // A legacy plugin may be registered for version 1 and so have no log fields: its log goes through the hook.
    // With no log of the caller's own, begin() keeps the sink in use (a legacy caller's).
    UdaLegacyBracket bracket(plugin->pluginHandle, &child->error_stack, caller_logs ? nested_log : nullptr,
                             caller_logs ? &nested_log_context : nullptr, caller_logs ? log_level : UDA_LOG_NONE);

    UdaHostInterfaceScope host_interface(child);
    return plugin->idamPlugin(child);
}

int udaCallPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* signal)
{
    if (plugin_interface == nullptr) {
        return 999;
    }
    return call_plugin(plugin_interface, plugin_interface->pluginList, signal);
}

int callPlugin(const PLUGINLIST* pluginlist, const char* signal, const IDAM_PLUGIN_INTERFACE* old_plugin_interface)
{
    // The parent interface is always a writable host object (the child already writes to its data_block); the
    // const qualifier is historical. Errors from the child are merged into the parent's error_stack.
    return call_plugin(const_cast<IDAM_PLUGIN_INTERFACE*>(old_plugin_interface), pluginlist, signal);
}
