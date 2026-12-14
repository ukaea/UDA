#include "pluginLoaderCore.h"

#include <dlfcn.h>

#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <utility>

#include <fmt/format.h>

#include <logging/logging.h>
#include <plugins/pluginAbiCheck.h>
#include <plugins/udaPlugin.h>

namespace {

// A dlopen() failure that names one of UDA's own libraries by its pre-2.10 SONAME (libuda_client.so.2, or
// libuda_client.2.dylib on macOS) means the plugin was built against an older UDA: since 2.10 the ABI version is part
// of the name (libuda_client.so.2.10), and the old name is no longer installed.
bool names_pre_2_10_uda_library(const char* errmsg)
{
    if (errmsg == nullptr) {
        return false;
    }
    const std::string msg = errmsg;
    for (const char* lib : {"libuda_", "libfatuda_"}) {
        for (auto pos = msg.find(lib); pos != std::string::npos; pos = msg.find(lib, pos + 1)) {
            const auto end = msg.find_first_of(": \n", pos);
            const std::string name = msg.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
            const auto so = name.find(".so.2");
            if (so != std::string::npos && (name.size() == so + 5 || name[so + 5] != '.')) {
                return true;
            }
            if (name.size() > 8 && name.compare(name.size() - 8, 8, ".2.dylib") == 0) {
                return true;
            }
        }
    }
    return false;
}

} // namespace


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
    if (plugin->status == UDA_PLUGIN_ABI_REFUSED) {
        return udaPluginAbiRefusalText(plugin->format, plugin->library) + "; see server log";
    }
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
            if (names_pre_2_10_uda_library(errmsg)) {
                UDA_DIAG_LOG(diag, UDA_LOG_ERROR,
                             "%s needs a UDA library of an older ABI (libuda_*.so.2 or .2.dylib): it was built "
                             "against an older UDA; rebuild it against this one\n", library);
            }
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
        // Before any plugin code is called, in eager and lazy mode alike: a plugin built for another layout of the
        // shared structures corrupts the heap
        const unsigned int stamp = udaPluginAbiStamp(*handle, (const void*)fptr);
        if (stamp == UDA_PLUGIN_ABI_VERSION) {
            *funp = (PLUGINFUNP)fptr;
            return 0;
        }
        // A library registered under several names is refused once per name: log it once
        // (plugins are loaded from one thread, at start or on a plugin's first use, so no locking)
        static std::set<std::pair<std::string, unsigned int>> logged_refusals;
        if (logged_refusals.insert({full_path, stamp}).second) {
            UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "Refusing plugin library %s: stamp %u (0 = none); this server needs ABI %d\n",
                         full_path.c_str(), stamp, UDA_PLUGIN_ABI_VERSION);
        }
        if (report_errors) {
            udaDiagAddError(diag, UDA_CODE_ERROR_TYPE, location, 999, udaPluginAbiRefusalText(nullptr, library).c_str());
        }
        if (opened_here) {
            dlclose(*handle);
            *handle = nullptr;
        }
        return UDA_PLUGIN_ABI_REFUSED;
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
    const int rc = udaLoadPluginSymbol(&handle, plugin->library, plugin->symbol, &funp, diag, 0, location);
    if (rc != 0) {
        // Final: no retry, no repeated log. A refusal for the plugin ABI is kept distinct so the client is told to rebuild
        plugin->status = rc == UDA_PLUGIN_ABI_REFUSED ? UDA_PLUGIN_ABI_REFUSED : UDA_PLUGIN_NOT_OPERATIONAL;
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
