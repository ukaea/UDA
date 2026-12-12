#pragma once

#ifndef UDA_SERVER_PLUGINLOADERCORE_H
#define UDA_SERVER_PLUGINLOADERCORE_H

// Internal to the server and the plugin support library; not installed.

#ifdef __cplusplus
#include <string>
#endif

#include "pluginLoader.h"

// Open `library` (under UDA_PLUGIN_DIR if that is set) unless *handle is already open, and find `symbol` in it: the
// shared core of getPluginAddress() and udaEnsurePluginLoaded(). *handle is a handle opened here or passed in (one
// handle may serve several plugins of a library). Returns 0, UDA_PLUGIN_ABI_REFUSED (plugins/pluginAbiCheck.h) if the
// library does not carry this server's plugin ABI stamp (nothing from it is called), or 999, with the reason in diag's log; with report_errors
// also a short message (no server paths, no dlerror() text) in diag's errors, recorded under `location`. A handle
// opened here is closed again if the symbol is not found.
int udaLoadPluginSymbol(void** handle, const char* library, const char* symbol, PLUGINFUNP* funp,
                        const UDA_DIAGNOSTICS* diag, int report_errors, const char* location);

// udaEnsurePluginLoaded() with the error records' location set by the caller (read_data and callPlugin keep the
// locations their errors have always had). Which entries count as "registered, not loaded" is decided in
// registered_not_loaded() of pluginLoader.cpp; initPluginList.cpp registers lazily the entries it matches.
int udaEnsurePluginLoadedAt(PLUGIN_DATA* plugin, const UDA_DIAGNOSTICS* diag, const char* location);

#ifdef __cplusplus
// The message a client sees for a registered external plugin that has no callable entry point. Built from the
// registration only: the dlopen/dlsym reason is in the server log. C++ only, and not exported.
std::string pluginLoadFailure(const PLUGIN_DATA* plugin);
#endif

#endif // UDA_SERVER_PLUGINLOADERCORE_H
