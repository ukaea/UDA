#ifndef UDA_PLUGINS_LEGACY_LEGACYPLUGINHOOKS_H
#define UDA_PLUGINS_LEGACY_LEGACYPLUGINHOOKS_H

// How the server talks to libuda_plugins_legacy, the deprecated plugin API (to be removed in 3.0).
//
// The server never links that library: it would bring a second definition of addIdamError(), udaLog(), ... into the
// server's own link. Instead udaInvokePlugin() looks these two functions up with dlsym() in the plugin it is about to
// call (and so in the copy of libuda_plugins_legacy that plugin uses) and, when they are there, brackets the call:
//
//     begin(log_function, log_context, log_level);   // legacy UDA_LOG output goes to the server's log
//     err = plugin(interface);
//     end(&interface->error_stack);                  // legacy addIdamError() records are appended to the interface
//
// A null log_function in begin() keeps the sink already in use, for a call made by a plugin that has none of its own.
//
// Every plugin call is bracketed, including a call from one plugin to another (udaDispatchPlugin() in udaPlugin.h).
// begin() saves the state of any call already in progress and end() restores it, so a legacy plugin that calls
// another plugin keeps its own pending errors, and a legacy child's errors are returned to its own caller.
//
// Plugins that do not link libuda_plugins_legacy do not have these symbols, and nothing extra happens.

#include <dlfcn.h>

#include <clientserver/udaDiagnostics.h>

#define UDA_LEGACY_PLUGIN_BEGIN_SYMBOL "udaLegacyPluginBegin"
#define UDA_LEGACY_PLUGIN_END_SYMBOL "udaLegacyPluginEnd"

typedef void (*UDA_LEGACY_PLUGIN_BEGIN_FUNCTION)(UDA_LOG_SINK_FUNCTION log_function, void* log_context, int log_level);
typedef void (*UDA_LEGACY_PLUGIN_END_FUNCTION)(UDA_ERROR_STACK* error_stack);

// The hooks as seen from one plugin: both set if it uses libuda_plugins_legacy, otherwise neither. dlsym() on the
// plugin's handle also searches the libraries the plugin depends on (on Windows, dlfcn-win32 only searches the module
// itself, so fall back to every loaded module).
struct UdaLegacyHooks {
    UDA_LEGACY_PLUGIN_BEGIN_FUNCTION begin = nullptr;
    UDA_LEGACY_PLUGIN_END_FUNCTION end = nullptr;
};

#ifdef __cplusplus
inline void* udaLegacyFindSymbol(void* handle, const char* name)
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

// handle is a plugin's dlopen() handle; null (built into the server) has no hooks
inline UdaLegacyHooks udaLegacyFindHooks(void* handle)
{
    UdaLegacyHooks hooks;
    if (handle == nullptr) {
        return hooks;
    }
    *(void**)(&hooks.begin) = udaLegacyFindSymbol(handle, UDA_LEGACY_PLUGIN_BEGIN_SYMBOL);
    *(void**)(&hooks.end) = udaLegacyFindSymbol(handle, UDA_LEGACY_PLUGIN_END_SYMBOL);
    if (hooks.begin == nullptr || hooks.end == nullptr) {
        return {};
    }
    return hooks;
}

// The bracket around one plugin call: begin() on construction, end() on destruction, so the legacy library is never left
// pointing at this frame even if the plugin throws. Nothing happens for a plugin without the hooks. Used by every call
// path (udaInvokePlugin(), udaDispatchPlugin()); each supplies its own log routing.
class UdaLegacyBracket {
public:
    // log_function / log_context / log_level are passed to begin(); a null log_function keeps the sink in use.
    // error_stack is the stack of the interface the plugin is called with: end() appends the legacy records to it.
    UdaLegacyBracket(void* plugin_handle, UDA_ERROR_STACK* error_stack, UDA_LOG_SINK_FUNCTION log_function,
                     void* log_context, int log_level)
        : _hooks(udaLegacyFindHooks(plugin_handle)), _error_stack(error_stack)
    {
        if (_hooks.begin != nullptr) {
            _hooks.begin(log_function, log_context, log_level);
        }
    }
    ~UdaLegacyBracket()
    {
        if (_hooks.end != nullptr) {
            _hooks.end(_error_stack);
        }
    }
    UdaLegacyBracket(const UdaLegacyBracket&) = delete;
    UdaLegacyBracket& operator=(const UdaLegacyBracket&) = delete;

private:
    UdaLegacyHooks _hooks;
    UDA_ERROR_STACK* _error_stack;
};
#endif

#endif // UDA_PLUGINS_LEGACY_LEGACYPLUGINHOOKS_H
