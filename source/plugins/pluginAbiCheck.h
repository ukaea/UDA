#ifndef UDA_PLUGINS_PLUGINABICHECK_H
#define UDA_PLUGINS_PLUGINABICHECK_H

// Server-side check of the plugin ABI stamp (UDA_PLUGIN_ABI_VERSION in pluginStructs.h) of a loaded plugin library, and
// the status and message for a library that is refused. Header-only so the servers, the plugin library and the tests
// share one definition; not installed. C++ only.

#include <cstring>
#include <string>

#if !defined(_WIN32)
#  include <dlfcn.h>
#endif

#include <plugins/pluginStructs.h>

// The PLUGIN_DATA status of a plugin whose library was refused because of its ABI stamp, and what getPluginAddress()
// returns for it. (Not UDA_PLUGIN_OPERATIONAL, so a refused plugin is never called.)
#define UDA_PLUGIN_ABI_REFUSED 2

/**
 * The plugin ABI stamp of a dlopen()ed plugin library, to be compared with UDA_PLUGIN_ABI_VERSION. Call it before any
 * plugin code (apart from its static initialisers, which dlopen has already run) is used.
 *
 * The stamp must be in the same library as the plugin's entry point. dlsym() on a handle also searches the libraries the
 * plugin depends on, so a plugin built before the stamp existed would otherwise appear to carry the stamp of a library it
 * merely links (any non-plugin library built from the plugin headers without UDA_PLUGIN_NO_ABI_STAMP has one).
 *
 * @param handle the dlopen() handle of the plugin library
 * @param entry the address of the plugin's entry point, from dlsym() on the same handle
 * @return the stamp, or 0 if the plugin's own library has none (built before 2.10). On Windows there is no stamp and no
 *         check: always UDA_PLUGIN_ABI_VERSION.
 */
inline unsigned int udaPluginAbiStamp(void* handle, const void* entry)
{
#if defined(_WIN32)
    (void)handle;
    (void)entry;
    return UDA_PLUGIN_ABI_VERSION;
#else
    dlerror();
    const void* stamp = dlsym(handle, UDA_PLUGIN_ABI_SYMBOL);
    if (stamp == nullptr) {
        return 0;
    }
    Dl_info stamp_info;
    Dl_info entry_info;
    if (dladdr(stamp, &stamp_info) == 0 || dladdr(entry, &entry_info) == 0 || stamp_info.dli_fbase != entry_info.dli_fbase) {
        return 0;
    }
    return *static_cast<const unsigned int*>(stamp);
#endif
}

/**
 * The message for a client whose request needs a plugin refused because of its ABI stamp. Names the library by its
 * basename, so the server's directory layout is not revealed; the exact stamp is in the server log.
 *
 * @param plugin the registered plugin name, or nullptr when only the library is known
 */
inline std::string udaPluginAbiRefusalText(const char* plugin, const char* library)
{
    const char* slash = std::strrchr(library, '/');
    const std::string basename = slash != nullptr ? slash + 1 : library;
    const std::string what = plugin != nullptr ? std::string("Plugin ") + plugin + " (" + basename + ")"
                                               : "Plugin library " + basename;
    return what + " was not built for this server's plugin ABI (needs 2.10+ headers): rebuild it";
}

#endif // UDA_PLUGINS_PLUGINABICHECK_H
