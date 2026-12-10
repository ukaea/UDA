#pragma once

#ifndef UDA_SERVER_INITPLUGINLIST_H
#define UDA_SERVER_INITPLUGINLIST_H

#include <cstddef>

#include <clientserver/udaStructs.h>
#include <plugins/pluginStructs.h>
#include <clientserver/export.h>

void initPluginList(PLUGINLIST* plugin_list, ENVIRONMENT* environment);
bool reservePluginList(PLUGINLIST* plugin_list, std::size_t required);

#endif // UDA_SERVER_INITPLUGINLIST_H
