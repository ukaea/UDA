#pragma once

#ifndef UDA_GETPLUGIN_ADDRESS_H
#define UDA_GETPLUGIN_ADDRESS_H

#include <string>

#include <plugins/udaPlugin.h>
#include <clientserver/export.h>

int getPluginAddress(void **pluginHandle, const char *library, const char *symbol, PLUGINFUNP *pluginfunp);

// Final path component of a library name, so messages sent to clients do not reveal the server's directory layout.
std::string libraryBasename(const char* library);

// Message for a client that requests a registered external plugin which has no callable entry point. Built from the
// registration only: the dlopen/dlsym reason is in the server log.
std::string pluginLoadFailure(const PLUGIN_DATA* plugin);

#endif // UDA_GETPLUGIN_ADDRESS_H
