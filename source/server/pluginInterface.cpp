#include "pluginInterface.h"

#include <cstring>
#include <dlfcn.h>

#include <clientserver/errorLog.h>
#include <logging/logging.h>
#include <plugins/legacy/legacyPluginHooks.h>

namespace {

// The deprecated plugin API's hooks (plugins/legacy/legacyPluginHooks.h), as seen from this plugin: both set if it
// uses libuda_plugins_legacy, otherwise neither. dlsym() on the plugin's handle also searches the libraries the
// plugin depends on (on Windows, dlfcn-win32 only searches the module itself, so fall back to every loaded module).
struct LegacyHooks {
    UDA_LEGACY_PLUGIN_BEGIN_FUNCTION begin = nullptr;
    UDA_LEGACY_PLUGIN_END_FUNCTION end = nullptr;
};

void* find_symbol(void* handle, const char* name)
{
    void* symbol = dlsym(handle, name);
#ifdef _WIN32
    if (symbol == nullptr) {
        symbol = dlsym(RTLD_DEFAULT, name);
    }
#endif
    dlerror();    // a missing hook is not an error
    return symbol;
}

LegacyHooks find_legacy_hooks(const PLUGIN_DATA* plugin)
{
    LegacyHooks hooks;
    if (plugin->pluginHandle == nullptr) {
        return hooks;    // built into the server
    }
    *(void**)(&hooks.begin) = find_symbol(plugin->pluginHandle, UDA_LEGACY_PLUGIN_BEGIN_SYMBOL);
    *(void**)(&hooks.end) = find_symbol(plugin->pluginHandle, UDA_LEGACY_PLUGIN_END_SYMBOL);
    if (hooks.begin == nullptr || hooks.end == nullptr) {
        return {};
    }
    return hooks;
}

} // namespace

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
    LegacyHooks legacy = find_legacy_hooks(plugin);
    if (legacy.begin != nullptr) {
        legacy.begin(udaHostPluginLog, plugin_interface->log_context, (int)udaGetLogLevel());
    }

    int err = plugin->idamPlugin(plugin_interface);

    if (legacy.end != nullptr) {
        legacy.end(&plugin_interface->error_stack);
    }
    udaMoveErrorsFromStack(&plugin_interface->error_stack);

    return err;
}
