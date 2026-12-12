/* A plugin written in C: it gets the stamp from the header, as a C++ plugin does. */
#include <plugins/pluginStructs.h>

UDA_PLUGIN_API int abi_fixture_entry(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    (void)plugin_interface;
    return 0;
}
