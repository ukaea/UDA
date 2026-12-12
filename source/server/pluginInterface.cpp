#include "pluginInterface.h"

#include <cstring>
#include <dlfcn.h>

#include <clientserver/errorLog.h>
#include <logging/logging.h>
#include <plugins/legacy/legacyPluginHooks.h>

void udaHostPluginLog(void* context, int level, const char* file, int line, const char* message)
{
    if (level < UDA_LOG_DEBUG || level > UDA_LOG_ACCESS || message == nullptr) {
        return;
    }
    auto name = static_cast<const char*>(context);

    // Forwarded synchronously to the server's own logger, which applies the configured level, sinks and flushing.
    // The server logger never writes to the protocol streams. Messages arrive without a trailing newline.
    if (name != nullptr && name[0] != '\0') {
        udaLogLine((LOG_LEVEL)level, file, line, "[%s] %s\n", name, message);
    } else {
        udaLogLine((LOG_LEVEL)level, file, line, "%s\n", message);
    }
}

void udaInitHostPluginInterface(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    memset(plugin_interface, 0, sizeof(IDAM_PLUGIN_INTERFACE));

    plugin_interface->interfaceVersion = UDA_PLUGIN_INTERFACE_VERSION;

    // Version 2 fields: harmless for version 1 plugins, which never read past error_stack
    plugin_interface->log_function = udaHostPluginLog;
    plugin_interface->log_level = (int)udaGetLogLevel();
}

int udaInvokePlugin(IDAM_PLUGIN_INTERFACE* plugin_interface, const PLUGIN_DATA* plugin)
{
    if (plugin == nullptr || plugin->idamPlugin == nullptr) {
        UDA_THROW_ERROR(999, "No plugin available for this request");
    }

    unsigned short version = udaNegotiatePluginInterfaceVersion(plugin, UDA_PLUGIN_INTERFACE_VERSION);
    if (version == 0) {
        char msg[STRING_LENGTH];
        udaPluginVersionRefusal(plugin, msg, STRING_LENGTH);
        UDA_LOG(UDA_LOG_ERROR, "%s\n", msg);
        UDA_THROW_ERROR(999, msg);
    }
    plugin_interface->interfaceVersion = version;
    plugin_interface->log_context = (void*)plugin->format;

    // A plugin still using the deprecated API logs through, and records errors in, libuda_plugins_legacy: connect
    // its log to this server's for the call, then collect its errors after the plugin's own
    UdaLegacyHooks legacy = udaLegacyFindHooks(plugin->pluginHandle);
    if (legacy.begin != nullptr) {
        legacy.begin(udaHostPluginLog, plugin_interface->log_context, (int)udaGetLogLevel());
    }

    // End the bracket even if the plugin throws, so the legacy library is never left pointing at this frame
    int err = 0;
    {
        struct EndGuard {
            UDA_LEGACY_PLUGIN_END_FUNCTION end;
            UDA_ERROR_STACK* stack;
            ~EndGuard()
            {
                if (end != nullptr) {
                    end(stack);
                }
            }
        } guard = {legacy.end, &plugin_interface->error_stack};
        err = plugin->idamPlugin(plugin_interface);
    }
    udaMoveErrorsFromStack(&plugin_interface->error_stack);

    return err;
}
