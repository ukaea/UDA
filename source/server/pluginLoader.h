#pragma once

#ifndef UDA_SERVER_PLUGINLOADER_H
#define UDA_SERVER_PLUGINLOADER_H

// Opening a registered plugin's shared library and finding its entry point at the plugin's first use, when the server
// registered it without loading it (UDA_PLUGIN_LAZY_LOAD=1, see initPluginList.cpp).
//
// Built into both the server and the plugin support library, so it depends only on clientserver and plugins: errors and
// logging go to the diagnostics context it is given, never to the server's own stack.

#ifdef __cplusplus
#include <string>
#endif

#include <plugins/pluginStructs.h>
#include <clientserver/export.h>
#include <clientserver/udaDiagnostics.h>

#ifdef __cplusplus
extern "C" {
#endif

// Make a plugin callable: if it is registered but not yet loaded (an external, operational, non-device entry with a
// library and symbol but no entry point), open its library and find its symbol. Returns 0 if the plugin is ready or
// there is nothing to load (internal, device, already loaded, or loaded eagerly). On failure returns 999, marks the
// plugin not operational (the failure is final: no retry) and records "Plugin X is registered but could not be loaded"
// on diag, which never names the server's directories; the library path and dlerror() text go to diag's log. A caller
// that has no log sink in diag gets no path, so give it the server's log where there is one.
//
// Callers must be serialised, as for the plugin list itself. The list does not move once initialised, so pointers to
// its entries stay valid.
LIBRARY_API int udaEnsurePluginLoaded(PLUGIN_DATA* plugin, const UDA_DIAGNOSTICS* diag);

#ifdef __cplusplus
}

// The message a client sees for a registered external plugin that has no callable entry point. Built from the
// registration only: the dlopen/dlsym reason is in the server log.
std::string pluginLoadFailure(const PLUGIN_DATA* plugin);
#endif

#endif // UDA_SERVER_PLUGINLOADER_H
