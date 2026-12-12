#include "getPluginAddress.h"

#include <cstdlib>

#include <clientserver/errorLog.h>
#include <clientserver/udaDiagnostics.h>

#include "pluginLoaderCore.h"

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
    const UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    return udaLoadPluginSymbol(pluginHandle, library, symbol, pluginfunp, &diag,
                               getenv("UDA_PLUGIN_FAIL_ON_LOAD") != nullptr, __func__);
}
