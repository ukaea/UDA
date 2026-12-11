// Uses only the deprecated plugin API, as a plugin written before plugin interface version 2 would
#include <cerrno>

#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/printStructs.h>
#include <clientserver/stringUtils.h>
#include <clientserver/udaTypes.h>
#include <logging/logging.h>
#include <plugins/udaPlugin.h>
#include <clientserver/export.h>

extern "C" LIBRARY_API int legacyTestPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface);

int legacyTestPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    if (plugin_interface->interfaceVersion > 1) {
        RAISE_PLUGIN_ERROR("Plugin Interface Version Unknown to this plugin");
    }
    if (plugin_interface->housekeeping) {
        return 0;
    }

    REQUEST_DATA* request = plugin_interface->request_data;
    DATA_BLOCK* data_block = plugin_interface->data_block;

    if (STR_IEQUALS(request->function, "raise")) {
        RAISE_PLUGIN_ERROR("legacy raise");
    } else if (STR_IEQUALS(request->function, "raiseAndExit")) {
        RAISE_PLUGIN_ERROR_AND_EXIT("legacy raise and exit", plugin_interface);
    } else if (STR_IEQUALS(request->function, "systemError")) {
        addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, ENOENT, "legacy system error");
        return ENOENT;
    } else if (STR_IEQUALS(request->function, "required")) {
        int value = 0;
        FIND_REQUIRED_INT_VALUE(request->nameValueList, value);
        return 0;
    } else if (STR_IEQUALS(request->function, "callraise")) {
        // A legacy plugin calling a legacy plugin: the child's error must reach the client
        return callPlugin(plugin_interface->pluginList, "LEGACYTEST::raise()", plugin_interface);
    } else if (STR_IEQUALS(request->function, "callcallraise")) {
        // Two levels of nesting
        return callPlugin(plugin_interface->pluginList, "LEGACYTEST::callraise()", plugin_interface);
    } else if (STR_IEQUALS(request->function, "parentpending")) {
        // The parent's own state must survive a nested legacy call: its pending error is reported after the child's,
        // and its log still reaches the server afterwards
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, 4242, "parent pending");
        int err = callPlugin(plugin_interface->pluginList, "LEGACYTEST::raise()", plugin_interface);
        UDA_LOG(UDA_LOG_ERROR, "legacy parent log line after child\n");
        return err != 0 ? err : 999;
    } else if (STR_IEQUALS(request->function, "calllog")) {
        // The child's log line must reach the server's log, and its result (42) the client
        return callPlugin(plugin_interface->pluginList, "LEGACYTEST::log()", plugin_interface);
    } else if (STR_IEQUALS(request->function, "log")) {
        // Succeeds: the log line should appear in the server's log, and the client gets 42
        UDA_LOG(UDA_LOG_ERROR, "legacy log line from LEGACYTEST::log()\n");
        printDataBlock(*data_block);
        initDataBlock(data_block);
        auto value = (int*)malloc(sizeof(int));
        *value = 42;
        data_block->rank = 0;
        data_block->data_n = 1;
        data_block->data_type = UDA_TYPE_INT;
        data_block->data = (char*)value;
        return 0;
    }

    RAISE_PLUGIN_ERROR("Unknown function requested!");
}
