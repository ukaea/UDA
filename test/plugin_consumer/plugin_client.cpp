#include <client/udaClient.h>
#include <plugins/udaPlugin.h>

extern "C" UDA_PLUGIN_API int consumerClientPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return setReturnDataIntScalar(plugin_interface->data_block, 18, getUdaBuildVersion());
}
