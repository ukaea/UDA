#include "pluginLoaderCore.h"

#include <dlfcn.h>

#include <cstdlib>
#include <cstring>
#include <string>

#include <fmt/format.h>

#include <logging/logging.h>
#include <plugins/udaPlugin.h>


namespace {

// A plugin that is registered as an external, operational function, file or server plugin but has not been loaded.
// initPluginList.cpp registers the same entries without loading them when UDA_PLUGIN_LAZY_LOAD is set: keep the two in
// step.
bool registered_not_loaded(const PLUGIN_DATA* plugin)
{
    return plugin->external == UDA_PLUGIN_EXTERNAL && plugin->status == UDA_PLUGIN_OPERATIONAL &&
           plugin->plugin_class != UDA_PLUGIN_CLASS_DEVICE && plugin->library[0] != '\0' &&
           plugin->symbol[0] != '\0' && plugin->idamPlugin == nullptr;
}

// Final path component of a library name, so messages sent to clients do not reveal the server's directory layout
std::string libraryBasename(const char* library)
{
    const char* slash = strrchr(library, '/');
    return slash != nullptr ? slash + 1 : library;
}

} // namespace


std::string pluginLoadFailure(const PLUGIN_DATA* plugin)
{
    return fmt::format("Plugin {} is registered but could not be loaded (library '{}', symbol '{}'); see server log",
                       plugin->format, libraryBasename(plugin->library), plugin->symbol);
}

int udaLoadPluginSymbol(void** handle, const char* library, const char* symbol, PLUGINFUNP* funp,
                        const UDA_DIAGNOSTICS* diag, int report_errors, const char* location)
{
    *funp = (PLUGINFUNP)nullptr;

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

    bool opened_here = false;

    if (*handle == nullptr) {
        if ((*handle = dlopen(full_path.c_str(), RTLD_LOCAL | RTLD_LAZY)) == nullptr) {
            const char* errmsg = dlerror();
            UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "Cannot open the target shared library %s: %s\n", library,
                         errmsg != nullptr ? errmsg : "unknown dlopen error");
            if (report_errors) {
                // dlerror() text can name server paths and dependency libraries: it is logged, not sent to clients
                udaDiagAddError(diag, UDA_CODE_ERROR_TYPE, location, 999,
                                fmt::format("Cannot open the target shared library {}; see server log",
                                            libraryBasename(library)).c_str());
            }
            return 999;
        }
        opened_here = true;
    }

    // Find the address of the required plugin function

    dlerror();    // clear any stale error so the check below only sees dlsym's
    int (* fptr)(IDAM_PLUGIN_INTERFACE*);
    *(void**)(&fptr) = dlsym(*handle, symbol);

    const char* errstr = dlerror();

    if (errstr == nullptr) {
        *funp = (PLUGINFUNP)fptr;
        return 0;
    }

    UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "Cannot locate symbol %s in the target shared library %s: %s\n", symbol,
                 library, errstr);
    if (report_errors) {
        udaDiagAddError(diag, UDA_CODE_ERROR_TYPE, location, 999,
                        fmt::format("Cannot locate symbol {} in the target shared library {}; see server log", symbol,
                                    libraryBasename(library)).c_str());
    }
    // Only close a handle opened by this call: a handle passed in may be in use by other plugins from this library
    if (opened_here) {
        dlclose(*handle);
        *handle = nullptr;
    }
    return 999;
}

int udaEnsurePluginLoadedAt(PLUGIN_DATA* plugin, const UDA_DIAGNOSTICS* diag, const char* location)
{
    if (plugin == nullptr || !registered_not_loaded(plugin)) {
        return 0;
    }

    // Each registration opens its own handle (the library is reference counted), so that closing every entry's
    // handle at the end balances, as it does for entries that share a library in eager mode
    void* handle = nullptr;
    PLUGINFUNP funp = nullptr;
    if (udaLoadPluginSymbol(&handle, plugin->library, plugin->symbol, &funp, diag, 0, location) != 0) {
        plugin->status = UDA_PLUGIN_NOT_OPERATIONAL;    // final: no retry, no repeated log
        udaDiagAddError(diag, UDA_CODE_ERROR_TYPE, location, 999, pluginLoadFailure(plugin).c_str());
        return 999;
    }
    plugin->pluginHandle = handle;
    plugin->idamPlugin = funp;
    UDA_DIAG_LOG(diag, UDA_LOG_INFO, "Plugin %s loaded at its first use (library %s)\n", plugin->format,
                 plugin->library);
    return 0;
}

int udaEnsurePluginLoaded(PLUGIN_DATA* plugin, const UDA_DIAGNOSTICS* diag)
{
    return udaEnsurePluginLoadedAt(plugin, diag, "udaEnsurePluginLoaded");
}
