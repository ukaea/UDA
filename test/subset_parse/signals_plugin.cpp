// Test fixture: signals named by the data attribute of a composite signal, which the bundled plugins do not read.
//   ONE    ten doubles 0..9, with a dimension of doubles 0..9
//   SCALAR one double, with no dimension
#include <cstdlib>
#include <cstring>

#include <clientserver/initStructs.h>
#include <clientserver/udaTypes.h>
#include <plugins/udaPlugin.h>

static char* ramp(int n)
{
    auto values = static_cast<double*>(malloc(n * sizeof(double)));
    for (int i = 0; i < n; ++i) {
        values[i] = i;
    }
    return reinterpret_cast<char*>(values);
}

extern "C" UDA_PLUGIN_API int signalsPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    plugin_interface->pluginVersion = 1;
    const REQUEST_DATA* request = plugin_interface->request_data;
    if (plugin_interface->housekeeping || strcmp(request->function, "init") == 0) {
        return 0;
    }

    const bool scalar = strcmp(request->signal, "SCALAR") == 0;
    if (!scalar && strcmp(request->signal, "ONE") != 0) {
        return 999;
    }
    const int n = scalar ? 1 : 10;

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);
    data_block->data_type = UDA_TYPE_DOUBLE;
    data_block->data_n = n;
    data_block->data = ramp(n);
    if (!scalar) {
        data_block->rank = 1;
        data_block->dims = static_cast<DIMS*>(malloc(sizeof(DIMS)));
        initDimBlock(data_block->dims);
        data_block->dims[0].data_type = UDA_TYPE_DOUBLE;
        data_block->dims[0].dim_n = n;
        data_block->dims[0].dim = ramp(n);
    }
    return 0;
}
