#ifndef UDA_SERVER_PLUGININTERFACE_H
#define UDA_SERVER_PLUGININTERFACE_H

#include <plugins/pluginStructs.h>
#include <clientserver/export.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Host-side helpers for calling plugins. Every site that calls a plugin entry point does so in two steps:
 *
 *     udaInitHostPluginInterface(&plugin_interface);
 *     plugin_interface.request_data = ...;                       // fill in the request
 *     int err = udaInvokePlugin(&plugin_interface, plugin);
 *
 * so that no field is left uninitialised, the interface version is negotiated in one place, and the plugin's errors
 * and diagnostics reach the server's own error stack and log.
 */

/**
 * Zero every field of the interface and install the host logging sink. The interface version is set to the host's
 * maximum until udaInvokePlugin() negotiates it with the plugin being called.
 */
LIBRARY_API void udaInitHostPluginInterface(IDAM_PLUGIN_INTERFACE* plugin_interface);

/**
 * Call a plugin's entry point:
 *   1. refuse a plugin without an entry point, or one registered for a newer interface version than this host's;
 *   2. give the plugin min(registered version, UDA_PLUGIN_INTERFACE_VERSION), so version 1 plugins keep working,
 *      and identify it in the log;
 *   3. call it (connecting the deprecated plugin API in libuda_plugins_legacy to this server for the call, when the
 *      plugin uses it);
 *   4. move the records on the interface's error stack onto the server error stack.
 *
 * @return the plugin's return code, or 999 (with an error recorded) if the plugin could not be called
 */
LIBRARY_API int udaInvokePlugin(IDAM_PLUGIN_INTERFACE* plugin_interface, const PLUGIN_DATA* plugin);

/**
 * Host logging sink installed by udaInitHostPluginInterface(). context is the plugin's format name (or NULL).
 */
LIBRARY_API void udaHostPluginLog(void* context, int level, const char* file, int line, const char* message);

/**
 * Create a stand-alone host plugin interface for request, with the server environment and a freshly initialised
 * plugin list. Free with udaFreePluginInterface().
 */
LIBRARY_API IDAM_PLUGIN_INTERFACE* udaCreatePluginInterface(const char* request);
LIBRARY_API void udaFreePluginInterface(IDAM_PLUGIN_INTERFACE* plugin_interface);

#ifdef __cplusplus
}
#endif

#endif // UDA_SERVER_PLUGININTERFACE_H
