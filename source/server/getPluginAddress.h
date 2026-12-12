#pragma once

#ifndef UDA_GETPLUGIN_ADDRESS_H
#define UDA_GETPLUGIN_ADDRESS_H

#include <string>

#include <plugins/udaPlugin.h>
#include "pluginLoader.h"
#include <clientserver/export.h>

int getPluginAddress(void **pluginHandle, const char *library, const char *symbol, PLUGINFUNP *pluginfunp);

// pluginLoadFailure(), the message for a registered plugin with no callable entry point, is in pluginLoaderCore.h

#endif // UDA_GETPLUGIN_ADDRESS_H
