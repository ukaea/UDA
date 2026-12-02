#pragma once

#ifndef UDA_GETPLUGIN_ADDRESS_H
#define UDA_GETPLUGIN_ADDRESS_H

#include <string>

#include <plugins/udaPlugin.h>
#include <clientserver/export.h>

int getPluginAddress(void **pluginHandle, const char *library, const char *symbol, PLUGINFUNP *pluginfunp);

// Explains why a registered external plugin has no callable entry point, including the dlopen/dlsym error recorded by
// getPluginAddress() when there was one. Pass include_paths = false for messages sent to clients: every path is then
// reduced to its file name so the server's directory layout is not revealed.
std::string pluginLoadFailure(const PLUGIN_DATA* plugin, bool include_paths);

#endif // UDA_GETPLUGIN_ADDRESS_H
