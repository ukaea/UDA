// Written against the deprecated plugin API, as a plugin from before plugin interface version 2 would be.
#include <clientserver/errorLog.h>
#include <plugins/udaPlugin.h>

extern "C" UDA_PLUGIN_API int consumerLegacyPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    if (plugin_interface->interfaceVersion > 1) {
        RAISE_PLUGIN_ERROR("Plugin Interface Version Unknown to this plugin");
    }
    addIdamError(UDA_CODE_ERROR_TYPE, __func__, 19, "legacy smoke test");
    return setReturnDataIntScalar(plugin_interface->data_block, 19, nullptr);
}
