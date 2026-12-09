#include "getPluginAddress.h"

#include <dlfcn.h>
#include <cstdlib>
#include <cstring>
#include <fmt/format.h>

/**
 * Return the function address for plugin data readers located in external shared libraries
 *
 * @param pluginHandle the library handle: opened here if NULL, otherwise reused (it may be shared by several plugins)
 * @param library the full file path name to the registered plugin shared library
 * @param symbol the name of the library api function to be called
 * @param pluginfunp the address of the library function
 * @return 0 on success, 999 if the library or symbol could not be loaded; the reason is logged and queued (if UDA_PLUGIN_FAIL_ON_LOAD is set) without raw dlerror() text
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
            UDA_LOG(UDA_LOG_ERROR, "Cannot open the target shared library %s: %s\n", library,
                    errmsg != nullptr ? errmsg : "unknown dlopen error");
            if (fail_on_load != nullptr) {
                // dlerror() text can name server paths and dependency libraries: it is logged, not sent to clients
                UDA_ADD_ERROR(999, fmt::format("Cannot open the target shared library {}; see server log",
                                               libraryBasename(library)).c_str());
            }
            return 999;
        }
        opened_here = true;
    }

    // Register the handle with the plugin manager: Close at server shut down only

    // Find the address of the required plugin function

    dlerror();    // clear any stale error so the check below only sees dlsym's
    int (* fptr)(IDAM_PLUGIN_INTERFACE*);
    *(void**)(&fptr) = dlsym(*pluginHandle, symbol);

    const char* errstr = dlerror();

    if (errstr == nullptr) {
        *pluginfunp = (PLUGINFUNP)fptr;
    } else {
        UDA_LOG(UDA_LOG_ERROR, "Cannot locate symbol %s in the target shared library %s: %s\n", symbol, library,
                errstr);
        if (fail_on_load != nullptr) {
            UDA_ADD_ERROR(999, fmt::format("Cannot locate symbol {} in the target shared library {}; see server log",
                                           symbol, libraryBasename(library)).c_str());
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

std::string libraryBasename(const char* library)
{
    const char* slash = strrchr(library, '/');
    return slash != nullptr ? slash + 1 : library;
}

std::string pluginLoadFailure(const PLUGIN_DATA* plugin)
{
    return fmt::format("Plugin {} is registered but could not be loaded (library '{}', symbol '{}'); see server log",
                       plugin->format, libraryBasename(plugin->library), plugin->symbol);
}
