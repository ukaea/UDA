// A library with a plugin ABI stamp that is not itself a plugin (see abi_fixture.cpp).
#include <plugins/pluginStructs.h>

extern "C" UDA_PLUGIN_API int abi_fixture_dep_function()
{
    return udaPluginAbiVersion;
}
