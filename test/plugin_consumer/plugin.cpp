#include <plugins/udaPlugin.h>

extern "C" UDA_PLUGIN_API int consumerPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return setReturnDataIntScalar(plugin_interface->data_block, 17, nullptr);
}
