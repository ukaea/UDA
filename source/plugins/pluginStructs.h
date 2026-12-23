#ifndef UDA_PLUGINS_PLUGINSTRUCTS_H
#define UDA_PLUGINS_PLUGINSTRUCTS_H

#include <stdio.h>

#include <clientserver/udaStructs.h>
#include <clientserver/udaDiagnostics.h>
#include <structures/genStructs.h>
#include <clientserver/export.h>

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
//   2  adds, in this order after error_stack:
//        auth_payload   the verified bearer-token claims (null when there are none)
//        log_function, log_context, log_level   the host logging sink (see UDA_LOG_SINK_FUNCTION)
//
// Release 2.10 has a single version 2 containing all of these: there is no version 3. A plugin
// that only reads the version 1 fields is unaffected by the additions.
//
// The version is negotiated per plugin, as the client/server protocol version is: a plugin
// is called with the lower of this and the interface version it was registered with (the
// interface column of its udaPlugins.conf entry), so a plugin registered as version 1 keeps
// working unchanged and simply sees no claims and no host logging. See
// udaNegotiatePluginInterfaceVersion below.
//
// The structure a plugin is handed is always the full-size host one, whatever version was negotiated. A plugin must
// not read the version 2 fields of a version 1 interface, but the plugin support library may: it reads the host's log
// sink from any interface, only to log why a plugin that a plugin called could not be loaded. So an interface that a
// plugin builds itself and passes to callPlugin or udaDispatchPlugin must be a copy of the one it was given, or
// zero-initialised. The warning that a version 1 plugin uses the version 2 logging or claims API is stricter: the
// support library reads the version 2 fields of a version 1 interface for it only for the interface the host is
// passing to the plugin (udaInvokePlugin, or the child given to udaDispatchPlugin, which must be a copy or
// zero-initialised), never one a plugin built, whose version 2 fields may not exist.
#define UDA_PLUGIN_INTERFACE_VERSION 2

// The plugin ABI version: the layout of the structures a plugin shares with the server (CLIENT_BLOCK, DATA_BLOCK,
// IDAM_PLUGIN_INTERFACE, REQUEST_DATA, ...), which is fixed when the plugin is compiled. The server refuses a plugin
// library that does not carry a stamp of this exact version, because a plugin built against a different layout reads
// and writes the shared structures at the wrong offsets and corrupts the server's heap.
//   1  releases up to 2.9.x. These have no stamp, so "no stamp" means ABI 1.
//   2  release 2.10: CLIENT_BLOCK grew by the authentication block, shifting every DATA_BLOCK field after client_block.
// Bump this whenever the test_plugin_abi layout table changes. Appending fields to IDAM_PLUGIN_INTERFACE under a higher
// interface version (see UDA_PLUGIN_INTERFACE_VERSION) does not need a bump.
#define UDA_PLUGIN_ABI_VERSION 2

// The symbol the server looks for in a plugin library, in the same image as the plugin's entry point: a stamp found
// only in a library the plugin depends on does not count.
#define UDA_PLUGIN_ABI_SYMBOL "udaPluginAbiVersion"

// Every translation unit that includes this header defines the stamp: a plugin gets it by including pluginStructs.h
// (directly, or through udaPlugin.h) and nothing needs to be written. It is a weak, non-inline definition with C
// linkage, so it is valid in C and C++ of any standard, and the linker keeps one copy in each library.
// It must not be a C++17 inline variable: GCC emits those as STB_GNU_UNIQUE, which glibc binds process-wide, so every
// plugin's dlsym() would return the same copy and the stamp would say nothing about the plugin.
//
// UDA_PLUGIN_NO_ABI_STAMP, defined before including this header, suppresses the definition. The UDA tree defines it for
// all its targets, so that its libraries, server and wrappers do not export a stamp that is not a plugin's, and
// uda_plugin() defines UDA_PLUGIN_ABI_STAMP for the plugins it builds, which overrides it. Do not define
// UDA_PLUGIN_NO_ABI_STAMP in a plugin: it would then be refused.
//
// Windows has no stamp and the server does not check for one there: there is no Windows server in this release, and a
// weak dllexport definition is fragile on PE. A Windows plugin built for the wrong layout is not detected.
#if !defined(_WIN32) && (!defined(UDA_PLUGIN_NO_ABI_STAMP) || defined(UDA_PLUGIN_ABI_STAMP))
// extern under C++, where a namespace-scope const has internal linkage otherwise and GCC rejects a weak definition with
// internal linkage ("weak declaration must be public") even after an extern declaration. In C an initialised extern
// warns, and a const already has external linkage.
#  ifdef __cplusplus
extern
#  endif
__attribute__((weak, used)) UDA_PLUGIN_API const unsigned int udaPluginAbiVersion = UDA_PLUGIN_ABI_VERSION;
#endif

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
    // ---- Interface version 2: only read these when interfaceVersion >= 2, and in this order ----
    const AUTH_PAYLOAD* auth_payload;       // Verified bearer-token claims; NULL when there are none
    // Host logging sink, called synchronously with a fully formatted message without a trailing newline.
    // The message and log_context are only valid for the duration of the call: plugins must not retain them.
    UDA_LOG_SINK_FUNCTION log_function;     // NULL => plugin logging is a no-op
    void* log_context;                      // Host-owned context passed to log_function
    int log_level;                          // Host's current minimum LOG_LEVEL, so plugins can skip formatting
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
                                        // line, sixth field (column 5); 0 or missing => 1)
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

/**
 * The error message for a plugin that udaNegotiatePluginInterfaceVersion() refused (returned 0).
 */
static inline void udaPluginVersionRefusal(const PLUGIN_DATA* plugin, char* msg, size_t size)
{
    snprintf(msg, size, "Plugin %s is registered for interface version %d but this server supports up to version %d",
             plugin->format, (int)plugin->interfaceVersion, UDA_PLUGIN_INTERFACE_VERSION);
}

#ifdef __cplusplus
}
#endif

#endif // UDA_PLUGINS_PLUGINSTRUCTS_H
