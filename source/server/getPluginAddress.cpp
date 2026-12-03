#include "getPluginAddress.h"

#include <dlfcn.h>
#include <cstdlib>
#include <map>
#include <fmt/format.h>

namespace {

// Why each failed library (key: library) or entry point (key: library + "::" + symbol) could not be loaded. Kept here
// rather than in PLUGIN_DATA, whose layout is shared with plugins, so the reason can be sent to clients that request
// the plugin later.
std::map<std::string, std::string> load_failures;

std::string symbol_key(const char* library, const char* symbol)
{
    return fmt::format("{}::{}", library, symbol);
}

// Reduce every path in text to its final component, so messages sent to clients do not reveal the server's layout
// (dlerror() text starts with the full path of the library it failed on).
std::string strip_directories(const std::string& text)
{
    std::string result;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find_first_of(" \t\n", start);
        if (end == std::string::npos) {
            end = text.size();
        }
        std::string word = text.substr(start, end - start);
        size_t slash = word.find_last_of('/');
        result += slash == std::string::npos ? word : word.substr(slash + 1);
        if (end < text.size()) {
            result += text[end];
        }
        start = end + 1;
    }
    return result;
}

} // namespace

/**
 * Return the function address for plugin data readers located in external shared libraries
 *
 * @param pluginHandle the library handle: opened here if NULL, otherwise reused (it may be shared by several plugins)
 * @param library the full file path name to the registered plugin shared library
 * @param symbol the name of the library api function to be called
 * @param pluginfunp the address of the library function
 * @return 0 on success, 999 if the library or symbol could not be loaded (see pluginLoadFailure())
 */
int getPluginAddress(void** pluginHandle, const char* library, const char* symbol, PLUGINFUNP* pluginfunp)
{
    *pluginfunp = (PLUGINFUNP)nullptr;

    if (library[0] == '\0' || symbol[0] == '\0') {
        // Nothing to 'point' to! Is this an Error?
        return 0;
    }

    const char* plugin_dir = getenv("UDA_PLUGIN_DIR");
    std::string full_path;
    if (plugin_dir != nullptr) {
        full_path = fmt::format("{}/{}", plugin_dir, library);
    } else {
        full_path = library;
    }

    // Open the named library

    const char* fail_on_load = getenv("UDA_PLUGIN_FAIL_ON_LOAD");
    bool opened_here = false;

    if (*pluginHandle == nullptr) {
        if ((*pluginHandle = dlopen(full_path.c_str(), RTLD_LOCAL | RTLD_LAZY)) == nullptr) {
            const char* errmsg = dlerror();
            std::string reason = errmsg != nullptr ? errmsg : "unknown dlopen error";
            UDA_LOG(UDA_LOG_ERROR, "Cannot open the target shared library %s: %s\n", library, reason.c_str());
            load_failures[library] = reason;
            if (fail_on_load != nullptr) {
                UDA_ADD_ERROR(999, "Cannot open the target shared library");
                UDA_ADD_ERROR(999, strip_directories(reason).c_str());
            }
            return 999;
        }
        opened_here = true;
        load_failures.erase(library);
    }

    // Register the handle with the plugin manager: Close at server shut down only

    // Find the address of the required plugin function

    dlerror();    // clear any stale error so the check below only sees dlsym's
    int (* fptr)(IDAM_PLUGIN_INTERFACE*);
    *(void**)(&fptr) = dlsym(*pluginHandle, symbol);

    const char* errstr = dlerror();

    if (errstr == nullptr) {
        *pluginfunp = (PLUGINFUNP)fptr;
        load_failures.erase(symbol_key(library, symbol));
    } else {
        std::string reason = errstr;
        UDA_LOG(UDA_LOG_ERROR, "Cannot locate symbol %s in the target shared library %s: %s\n", symbol, library,
                reason.c_str());
        load_failures[symbol_key(library, symbol)] = reason;
        if (fail_on_load != nullptr) {
            UDA_ADD_ERROR(999, "Cannot locate the data reader with the target shared library");
            UDA_ADD_ERROR(999, strip_directories(reason).c_str());
        }
        // Only close a handle opened by this call: a handle passed in may be in use by other plugins from this library
        if (opened_here) {
            dlclose(*pluginHandle);
            *pluginHandle = nullptr;
        }
        return 999;
    }

    return 0;
}

std::string pluginLoadFailure(const PLUGIN_DATA* plugin, bool include_paths)
{
    std::string reason;
    auto found = load_failures.find(symbol_key(plugin->library, plugin->symbol));
    if (found == load_failures.end()) {
        found = load_failures.find(plugin->library);
    }
    if (found != load_failures.end()) {
        reason = ": " + found->second;
    } else if (plugin->library[0] == '\0' || plugin->symbol[0] == '\0') {
        reason = ": no library or entry point symbol is registered for it";
    }
    std::string message = fmt::format("Plugin {} is registered but could not be loaded (library '{}', symbol '{}'){}",
                                      plugin->format, plugin->library, plugin->symbol, reason);
    return include_paths ? message : strip_directories(message);
}
