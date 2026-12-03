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
// Plugins that do not link libuda_plugins_legacy do not have these symbols, and nothing extra happens.

#include <clientserver/udaDiagnostics.h>

#define UDA_LEGACY_PLUGIN_BEGIN_SYMBOL "udaLegacyPluginBegin"
#define UDA_LEGACY_PLUGIN_END_SYMBOL "udaLegacyPluginEnd"

typedef void (*UDA_LEGACY_PLUGIN_BEGIN_FUNCTION)(UDA_LOG_SINK_FUNCTION log_function, void* log_context, int log_level);
typedef void (*UDA_LEGACY_PLUGIN_END_FUNCTION)(UDA_ERROR_STACK* error_stack);

#endif // UDA_PLUGINS_LEGACY_LEGACYPLUGINHOOKS_H
