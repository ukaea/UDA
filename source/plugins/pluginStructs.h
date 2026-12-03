#ifndef UDA_PLUGINS_PLUGINSTRUCTS_H
#define UDA_PLUGINS_PLUGINSTRUCTS_H

#include <stdio.h>

#include <clientserver/udaStructs.h>
#include <structures/genStructs.h>

#ifdef __cplusplus
extern "C" {
#endif

enum pluginClass {
    UDA_PLUGIN_CLASS_UNKNOWN,
    UDA_PLUGIN_CLASS_FILE,         // File format access
    UDA_PLUGIN_CLASS_SERVER,       // Server protocol access
    UDA_PLUGIN_CLASS_FUNCTION,     // Server-side function transformation
    UDA_PLUGIN_CLASS_DEVICE,       // Server to Server chaining, i.e. Pass the request to an external server
    UDA_PLUGIN_CLASS_OTHER
};

struct PluginList;              // Forward declaration
typedef struct PluginList PLUGINLIST;

typedef struct AuthPayload AUTH_PAYLOAD;

// The highest IDAM_PLUGIN_INTERFACE version this server implements. Each version only adds
// fields at the end of the struct.
//   1  the original interface
//   2  adds auth_payload (the verified bearer-token claims; null when there are none)
//
// The version is negotiated per plugin, as the client/server protocol version is: a plugin
// is called with the lower of this and the interface version it was registered with (the
// interface column of its udaPlugins.conf entry), so a plugin registered as version 1 keeps
// working unchanged and simply sees no claims. See udaNegotiatePluginInterfaceVersion below.
#define UDA_PLUGIN_INTERFACE_VERSION 2

typedef struct IdamPluginInterface {    // Standard Plugin interface
    unsigned short interfaceVersion;    // Interface Version: see udaNegotiatePluginInterfaceVersion
    unsigned short pluginVersion;       // Plugin Version
    unsigned short sqlConnectionType;   // Which SQL is the server connected to
    unsigned short verbose;             // Spare! Use (errout!=NULL) instead  *** Deprecated
    unsigned short housekeeping;        // Housekeeping Directive
    unsigned short changePlugin;        // Use a different Plugin to access the data
    FILE* dbgout;
    FILE* errout;
    DATA_BLOCK* data_block;
    REQUEST_DATA* request_data;
    CLIENT_BLOCK* client_block;
    DATA_SOURCE* data_source;
    SIGNAL_DESC* signal_desc;
    const ENVIRONMENT* environment;           // Server environment
    LOGMALLOCLIST* logmalloclist;
    USERDEFINEDTYPELIST* userdefinedtypelist;
    void* sqlConnection;                // Opaque structure
    const PLUGINLIST* pluginList;       // List of data readers, filters, models, and servers
    UDA_ERROR_STACK error_stack;
    const AUTH_PAYLOAD* auth_payload;   // Interface version 2 and later
} IDAM_PLUGIN_INTERFACE;

typedef int (* PLUGINFUNP)(IDAM_PLUGIN_INTERFACE*);             // Plugin function type

typedef struct PluginData {
    char format[STRING_LENGTH];         // File format, or Function library or Server protocol or External Device name
    char library[STRING_LENGTH];        // external plugin shared library name (must be on Server library search path)
    char symbol[STRING_LENGTH];         // external plugin symbol name
    char method[STRING_LENGTH];         // Method to use for Data Readers (FILE Plugin Class)
    char extension[STRING_LENGTH];      // File Extension (Not Case sensitive)
    char deviceProtocol[STRING_LENGTH]; // Server protocol substitute for Device name
    char deviceHost[STRING_LENGTH];     // Server Host substitute for Device name
    char devicePort[STRING_LENGTH];     // Server Port substitute for Device name
    char desc[STRING_LENGTH];           // Description of the plugin
    char example[STRING_LENGTH];        // Examples of Use
    int request;                        // unique request ID
    unsigned short plugin_class;        // the plugin class: File, Server, Function, Device
    unsigned short external;            // Flag the plugin is accessed via a separate shared library
    unsigned short status;              // Plugin operational: external library opened or internal
    unsigned short is_private;          // The service is private and can NOT be used by external clients
    unsigned short cachePermission;     // The server's internal state may be dependent on previous calls
    // so the returned data are not suitable for caching on the client.
    // This is used to inform the client how to manage the returned data
    unsigned short interfaceVersion;    // Maximum interface version the plugin supports (registration config
                                        // column 5; 0 or missing => 1)
    void* pluginHandle;                 // Plugin Library handle
    PLUGINFUNP idamPlugin;              // Plugin function address
} PLUGIN_DATA;

struct PluginList {
    int count;              // the number of plugins
    int mcount;             // malloc count allocated
    PLUGIN_DATA* plugin;
};

/**
 * The interface version to give a plugin: its registered version, capped at caller_version (the version the caller
 * itself was given; UDA_PLUGIN_INTERFACE_VERSION for the server). A registered version of 0 means 1.
 *
 * @return the negotiated version, or 0 if the plugin needs a newer interface than this host supports
 */
static inline unsigned short udaNegotiatePluginInterfaceVersion(const PLUGIN_DATA* plugin, int caller_version)
{
    int registered = plugin->interfaceVersion > 0 ? plugin->interfaceVersion : 1;
    if (registered > UDA_PLUGIN_INTERFACE_VERSION) {
        return 0;
    }
    return (unsigned short)(registered < caller_version ? registered : caller_version);
}

#ifdef __cplusplus
}
#endif

#endif // UDA_PLUGINS_PLUGINSTRUCTS_H
