#ifndef UDA_PLUGIN_BYTESPLUGIN_H
#define UDA_PLUGIN_BYTESPLUGIN_H

#include <plugins/udaPlugin.h>
#include <clientserver/export.h>

#ifdef __cplusplus
extern "C" {
#endif

#define THISPLUGIN_VERSION                  1
#define THISPLUGIN_MAX_INTERFACE_VERSION    UDA_PLUGIN_REGISTERED_INTERFACE_VERSION   // INTERFACE_VERSION in CMakeLists.txt
#define THISPLUGIN_DEFAULT_METHOD           "help"

LIBRARY_API int bytesPlugin(IDAM_PLUGIN_INTERFACE * idam_plugin_interface);

#ifdef __cplusplus
}
#endif

#endif // UDA_PLUGIN_BYTESPLUGIN_H
