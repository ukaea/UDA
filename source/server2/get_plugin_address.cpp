#include "get_plugin_address.hpp"

#include <dlfcn.h>
#include <cstdlib>
#include <fmt/format.h>

#include <common/uda_env_options.hpp>
#include <plugins/pluginAbiCheck.h>

/**
 * Return the function address for plugin data readers located in external shared libraries
 *
 * @param pluginHandle
 * @param library the full file path name to the registered plugin shared library
 * @param symbol the name of the library api function to be called
 * @param pluginfunp the address of the library function
 * @return
 */
int uda::get_plugin_address(void** pluginHandle, const char* library, const char* symbol, PLUGINFUNP* pluginfunp)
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
        full_path = strdup(library);
    }

    // Open the named library

    const bool fail_on_load = uda::common::env_config::plugin_fail_on_load(
        [](const std::string& message) { UDA_LOG(UDA_LOG_WARN, "%s\n", message.c_str()); });

    if (*pluginHandle == nullptr) {
        if ((*pluginHandle = dlopen(full_path.c_str(), RTLD_LOCAL | RTLD_LAZY)) == nullptr) {
            const char* errmsg = dlerror();
            UDA_LOG(UDA_LOG_ERROR, "Cannot open the target shared library %s: %s\n", library, errmsg);
            if (fail_on_load) {
                UDA_ADD_ERROR(999, "Cannot open the target shared library");
                UDA_ADD_ERROR(999, errmsg);
            }
            return 999;
        }
    }

    // Register the handle with the plugin manager: Close at server shut down only

    // Find the address of the required plugin function

    int (* fptr)(IDAM_PLUGIN_INTERFACE*);
    *(void**)(&fptr) = dlsym(*pluginHandle, symbol);

    char* errstr = dlerror();

    if (errstr == nullptr) {
        const unsigned int stamp = udaPluginAbiStamp(*pluginHandle, (const void*)fptr);
        if (stamp != UDA_PLUGIN_ABI_VERSION) {
            UDA_LOG(UDA_LOG_ERROR, "Refusing plugin library %s: stamp %u (0 = none); this server needs ABI %d\n",
                    full_path.c_str(), stamp, UDA_PLUGIN_ABI_VERSION);
            if (fail_on_load) {
                UDA_ADD_ERROR(999, udaPluginAbiRefusalText(nullptr, library).c_str());
            }
            dlclose(*pluginHandle);
            *pluginHandle = nullptr;
            return 999;
        }
        *pluginfunp = (PLUGINFUNP)fptr;
    } else {
        UDA_LOG(UDA_LOG_ERROR, "Cannot open the target shared library %s: %s\n", library, errstr);
        if (fail_on_load) {
            UDA_ADD_ERROR(999, "Cannot locate the data reader with the target shared library");
            UDA_ADD_ERROR(999, errstr);
        }
        dlclose(pluginHandle);
        *pluginHandle = nullptr;
        return 999;
    }

    return 0;
}