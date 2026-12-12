#include "initPluginList.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>

#include <cache/memcache.hpp>
#include <clientserver/stringUtils.h>
#include <clientserver/unique_resource.hpp>
#include <server/serverPlugin.h>
#include <fmt/format.h>

#include "getPluginAddress.h"

#include <common/uda_env_options.hpp>
#include <plugins/pluginAbiCheck.h>

namespace {
constexpr std::size_t initial_plugin_capacity = 8;
}

bool reservePluginList(PLUGINLIST* plugin_list, std::size_t required)
{
    const auto current = static_cast<std::size_t>(plugin_list->mcount);
    if (required <= current) {
        return true;
    }

    constexpr auto max_capacity = std::min<std::size_t>(
            std::numeric_limits<int>::max(), std::numeric_limits<std::size_t>::max() / sizeof(PLUGIN_DATA));
    if (required > max_capacity) {
        return false;
    }

    const auto capacity = std::max({initial_plugin_capacity, required, std::min(current * 2, max_capacity)});
    auto* entries = static_cast<PLUGIN_DATA*>(std::realloc(plugin_list->plugin, capacity * sizeof(PLUGIN_DATA)));
    if (entries == nullptr) {
        return false;
    }
    plugin_list->plugin = entries;
    plugin_list->mcount = static_cast<int>(capacity);
    return true;
}

// UDA_PLUGIN_LAZY_LOAD: register external plugins at start and load each at its first use (udaEnsurePluginLoaded).
// A true value is 1, true, yes or on; unset, empty or false (0, false, no, off) loads at start. An unrecognised value
// loads at start and is logged. Called once, as the list is initialised.
static bool lazy_load_enabled()
{
    using namespace uda::common::env_config;
    const char* value = get_env("UDA_PLUGIN_LAZY_LOAD");
    if (value == nullptr || value[0] == '\0') {
        return false;
    }
    if (strings_match(value, truthy_values)) {
        if (getenv("UDA_PLUGIN_FAIL_ON_LOAD") != nullptr) {
            UDA_LOG(UDA_LOG_WARN, "UDA_PLUGIN_FAIL_ON_LOAD has no effect at start with UDA_PLUGIN_LAZY_LOAD: a plugin "
                                  "that cannot be loaded is reported when it is first used\n");
        }
        return true;
    }
    if (!strings_match(value, falsey_values)) {
        UDA_LOG(UDA_LOG_WARN, "UDA_PLUGIN_LAZY_LOAD=%s is not a true or false value: plugins are loaded at start\n",
                value);
    }
    return false;
}

void initPluginList(PLUGINLIST* plugin_list, ENVIRONMENT* environment)
{
    *plugin_list = {};
    if (!reservePluginList(plugin_list, initial_plugin_capacity)) {
        UDA_ADD_ERROR(999, "Unable to allocate the server plugin list");
        return;
    }

    for (int i = 0; i < plugin_list->mcount; i++) {
        initPluginData(&plugin_list->plugin[i]);
    }

    //----------------------------------------------------------------------------------------------------------------------
    // Data Access Server Protocols

    // Generic

    strcpy(plugin_list->plugin[plugin_list->count].format, "GENERIC");
    plugin_list->plugin[plugin_list->count].request = REQUEST_READ_GENERIC;
    plugin_list->plugin[plugin_list->count].plugin_class = UDA_PLUGIN_CLASS_OTHER;
    plugin_list->plugin[plugin_list->count].is_private = UDA_PLUGIN_PUBLIC;
    strcpy(plugin_list->plugin[plugin_list->count].desc,
           "Generic Data Access request - no file format or server name specified, only the shot number");
    strcpy(plugin_list->plugin[plugin_list->count].example, R"(udaGetAPI("signal name", "12345"))");
    ++plugin_list->count;

    //----------------------------------------------------------------------------------------------------------------------
    // Complete Common Registration

    for (int i = 0; i < plugin_list->count; i++) {
        plugin_list->plugin[i].external = UDA_PLUGIN_INTERNAL;        // These are all linked as internal functions
        plugin_list->plugin[i].status = UDA_PLUGIN_OPERATIONAL;        // By default all these are available
        plugin_list->plugin[i].cachePermission = UDA_PLUGIN_CACHE_DEFAULT;    // OK or not for Client and Server to Cache
    }

    //----------------------------------------------------------------------------------------------------------------------
    // Server-Side Functions

    int pluginCount = plugin_list->count;        // Number of internal plugins before adding server-side

    strcpy(plugin_list->plugin[plugin_list->count].format, "SERVERSIDE");
    ++plugin_list->count;

    strcpy(plugin_list->plugin[plugin_list->count].format, "SSIDE");
    ++plugin_list->count;

    strcpy(plugin_list->plugin[plugin_list->count].format, "SS");
    ++plugin_list->count;

    for (int i = pluginCount; i < plugin_list->count; i++) {
        plugin_list->plugin[i].request = REQUEST_READ_GENERIC;
        plugin_list->plugin[i].plugin_class = UDA_PLUGIN_CLASS_FUNCTION;
        strcpy(plugin_list->plugin[i].symbol, "SERVERSIDE");
        strcpy(plugin_list->plugin[i].desc, "Inbuilt Serverside functions");
        plugin_list->plugin[i].is_private = UDA_PLUGIN_PUBLIC;
        plugin_list->plugin[i].library[0] = '\0';
        plugin_list->plugin[i].pluginHandle = nullptr;
        plugin_list->plugin[i].external = UDA_PLUGIN_INTERNAL;        // These are all linked as internal functions
        plugin_list->plugin[i].status = UDA_PLUGIN_OPERATIONAL;        // By default all these are available
        plugin_list->plugin[i].cachePermission = UDA_PLUGIN_CACHE_DEFAULT;    // OK or not for Client and Server to Cache
    }

    //----------------------------------------------------------------------------------------------------------------------
    // Read all other plugins registered via the server configuration file.

    {
        int rc = 0;
        static int offset = 0;
        char csvChar = ',';
        char buffer[STRING_LENGTH];
        char* root;
        char* config = getenv("UDA_PLUGIN_CONFIG");            // Server plugin configuration file
        const char* filename = "udaPlugins.conf";                // Default name
        std::string work;

        // Locate the plugin registration file

        if (config == nullptr) {
            root = getenv("UDA_SERVERROOT");                // Where udaPlugins.conf is located by default
            if (root == nullptr) {
                work = fmt::format("./{}", filename); // Default ROOT is the server's Working Directory
            } else {
                work = fmt::format("{}/{}", root, filename);
            }
        } else {
            work = config; // Alternative File Name and Path
        }

        // Read the registration file

        errno = 0;
        uda::UniqueFile conf{fopen(work.c_str(), "r")};
        if (!conf || errno != 0) {
            UDA_ADD_SYS_ERROR(strerror(errno));
            UDA_ADD_ERROR(999, "No Server Plugin Configuration File found!");
            return;
        }

        /*
        record format: csv, empty records ignored, comment begins #, max record size 1023;
        Organisation - context dependent - 10 fields
        Description field must not contain the csvChar character- ','
        A * (methodName) in field 5 is an ignorable placeholder

        1> Server plugins
        targetFormat,formatClass="server",librarySymbol,libraryName,methodName,interface,cachePermission,publicUse=,description,example
               2> Function library plugins
        targetFormat,formatClass="function",librarySymbol,libraryName,methodName,interface,cachePermission,publicUse,description,example
               3> File format
        targetFormat,formatClass="file",librarySymbol[.methodName],libraryName,fileExtension,interface,cachePermission,publicUse,description,example

               4> Internal Serverside function
               targetFormat,formatClass="function",librarySymbol="serverside",methodName,interface,cachePermission,publicUse,description,example
               5> External Device server re-direction
               targetFormat,formatClass="device",deviceProtocol,deviceHost,devicePort,interface,cachePermission,publicUse,description,example

        cachePermission and publicUse may use one of the following values: "Y|N,1|0,T|F,True|False"
        */

        const bool lazy_load = lazy_load_enabled();

        while (fgets(buffer, STRING_LENGTH - 1, conf.get()) != nullptr) {
            convertNonPrintable2(buffer);
            LeftTrimString(TrimString(buffer));
            do {
                if (buffer[0] == '#') break;
                if (strlen(buffer) == 0) break;
                if (!reservePluginList(plugin_list, static_cast<std::size_t>(plugin_list->count) + 1)) {
                    UDA_ADD_ERROR(999, "Unable to grow the server plugin list");
                    return;
                }
                char* next = buffer;
                initPluginData(&plugin_list->plugin[plugin_list->count]);
                for (int i = 0; i < 10; i++) {
                    char* csv = strchr(next, csvChar);                // Split the string
                    if (csv != nullptr && i <= 8) {
                        csv[0] = '\0';            // Extract the sub-string ignoring the example - has a comma within text
                    }
                    LeftTrimString(TrimString(next));
                    switch (i) {

                        case 0:
                            // File Format or Server Protocol or Library name or Device name etc.
                            strcpy(plugin_list->plugin[plugin_list->count].format, LeftTrimString(next));
                            // If the Format or Protocol is Not unique, the plugin that is selected will be the first one registered: others will be ignored.
                            break;

                        case 1:    // Plugin class: File, Server, Function or Device
                            plugin_list->plugin[plugin_list->count].plugin_class = UDA_PLUGIN_CLASS_FILE;
                            if (STR_IEQUALS(LeftTrimString(next), "server")) {
                                plugin_list->plugin[plugin_list->count].plugin_class = UDA_PLUGIN_CLASS_SERVER;
                            } else if (STR_IEQUALS(LeftTrimString(next), "function")) {
                                plugin_list->plugin[plugin_list->count].plugin_class = UDA_PLUGIN_CLASS_FUNCTION;
                            } else if (STR_IEQUALS(LeftTrimString(next), "file")) {
                                plugin_list->plugin[plugin_list->count].plugin_class = UDA_PLUGIN_CLASS_FILE;
                            } else if (STR_IEQUALS(LeftTrimString(next), "device")) {
                                plugin_list->plugin[plugin_list->count].plugin_class = UDA_PLUGIN_CLASS_DEVICE;
                            }
                            break;

                        case 2:
                            // Allow the same symbol (name of data access reader function or plugin entrypoint symbol) but from different libraries!
                            if (plugin_list->plugin[plugin_list->count].plugin_class != UDA_PLUGIN_CLASS_DEVICE) {
                                strcpy(plugin_list->plugin[plugin_list->count].symbol, LeftTrimString(next));
                                plugin_list->plugin[plugin_list->count].external = UDA_PLUGIN_EXTERNAL;        // External (not linked) shared library

                                if (plugin_list->plugin[plugin_list->count].plugin_class == UDA_PLUGIN_CLASS_FILE) {
                                    // Plugin method name using a dot syntax
                                    char* p;
                                    if ((p = strchr(plugin_list->plugin[plugin_list->count].symbol, '.')) != nullptr) {
                                        p[0] = '\0';                                // Remove the method name from the symbol text
                                        strcpy(plugin_list->plugin[plugin_list->count].method, &p[1]);        // Save the method name
                                    }
                                }

                            } else {
                                // Device name Substitution protocol
                                strcpy(plugin_list->plugin[plugin_list->count].deviceProtocol, LeftTrimString(next));
                            }
                            break;

                        case 3:    // Server Host or Name of the shared library - can contain multiple plugin symbols so may not be unique
                            if (plugin_list->plugin[plugin_list->count].plugin_class != UDA_PLUGIN_CLASS_DEVICE) {
                                strcpy(plugin_list->plugin[plugin_list->count].library, LeftTrimString(next));
                            } else {
                                strcpy(plugin_list->plugin[plugin_list->count].deviceHost, LeftTrimString(next));
                            }
                            break;

                        case 4:    // File extension or Method Name or Port number
                            // TODO: make extensions a list of valid extensions to minimise plugin duplication
                            if (plugin_list->plugin[plugin_list->count].plugin_class != UDA_PLUGIN_CLASS_DEVICE) {
                                if (plugin_list->plugin[plugin_list->count].plugin_class == UDA_PLUGIN_CLASS_FILE) {
                                    strcpy(plugin_list->plugin[plugin_list->count].extension, next);
                                } else if (next[0] != '*') {
                                    // Ignore the placeholder character *
                                    strcpy(plugin_list->plugin[plugin_list->count].method, next);
                                }
                            } else {
                                strcpy(plugin_list->plugin[plugin_list->count].devicePort, LeftTrimString(next));
                            }
                            break;

                        case 5:    // Maximum Plugin Interface Version supported by the plugin (default 1)
                            if (strlen(next) > 0) {
                                plugin_list->plugin[plugin_list->count].interfaceVersion = (unsigned short)atoi(next);
                            }
                            break;

                        case 6:    // Permission to Cache returned values

                            strcpy(plugin_list->plugin[plugin_list->count].desc, LeftTrimString(next));
                            if (plugin_list->plugin[plugin_list->count].desc[0] != '\0' && (
                                    plugin_list->plugin[plugin_list->count].desc[0] == 'Y' ||
                                    plugin_list->plugin[plugin_list->count].desc[0] == 'y' ||
                                    plugin_list->plugin[plugin_list->count].desc[0] == 'T' ||
                                    plugin_list->plugin[plugin_list->count].desc[0] == 't' ||
                                    plugin_list->plugin[plugin_list->count].desc[0] == '1')) {
                                plugin_list->plugin[plugin_list->count].cachePermission = UDA_PLUGIN_OK_TO_CACHE;      // True
                                plugin_list->plugin[plugin_list->count].desc[0] = '\0';
                            } else
                                plugin_list->plugin[plugin_list->count].cachePermission = UDA_PLUGIN_NOT_OK_TO_CACHE;   // False

                            break;

                        case 7:    // Private or Public plugin - i.e. available to external users

                            strcpy(plugin_list->plugin[plugin_list->count].desc, LeftTrimString(next));
                            if (plugin_list->plugin[plugin_list->count].desc[0] != '\0' && (
                                    plugin_list->plugin[plugin_list->count].desc[0] == 'Y' ||
                                    plugin_list->plugin[plugin_list->count].desc[0] == 'y' ||
                                    plugin_list->plugin[plugin_list->count].desc[0] == 'T' ||
                                    plugin_list->plugin[plugin_list->count].desc[0] == 't' ||
                                    plugin_list->plugin[plugin_list->count].desc[0] == '1')) {
                                plugin_list->plugin[plugin_list->count].is_private = UDA_PLUGIN_PUBLIC;
                                plugin_list->plugin[plugin_list->count].desc[0] = '\0';
                            }

                            break;

                        case 8:    // Description

                            strcpy(plugin_list->plugin[plugin_list->count].desc, LeftTrimString(next));
                            break;

                        case 9: {
                            // Example

                            LeftTrimString(next);
                            char* p = strchr(next, '\n');
                            if (p != nullptr) {
                                p[0] = '\0';
                            }
                            strcpy(plugin_list->plugin[plugin_list->count].example, LeftTrimString(next));
                            break;
                        }

                        default:
                            break;

                    }
                    if (csv != nullptr) next = &csv[1];    // Next element starting point
                }

                // Issue Unique request ID
                plugin_list->plugin[plugin_list->count].request = REQUEST_READ_START + offset++;
                plugin_list->plugin[plugin_list->count].pluginHandle = nullptr;            // Library handle: Not opened
                plugin_list->plugin[plugin_list->count].status = UDA_PLUGIN_NOT_OPERATIONAL;  // Not yet available
                rc = 0;    // A failure loading the previous entry must not mark this one as not operational

                // Internal Serverside function ?

                if (plugin_list->plugin[plugin_list->count].plugin_class == UDA_PLUGIN_CLASS_FUNCTION &&
                    STR_IEQUALS(plugin_list->plugin[plugin_list->count].symbol, "serverside") &&
                    plugin_list->plugin[plugin_list->count].library[0] == '\0') {
                    strcpy(plugin_list->plugin[plugin_list->count].symbol, "SERVERSIDE");
                    plugin_list->plugin[plugin_list->count].request = REQUEST_READ_GENERIC;
                    plugin_list->plugin[plugin_list->count].external = UDA_PLUGIN_INTERNAL;
                    plugin_list->plugin[plugin_list->count].status = UDA_PLUGIN_OPERATIONAL;
                }

                // Lazy loading (UDA_PLUGIN_LAZY_LOAD): register an external plugin as operational and open its library at
                // its first use (udaEnsurePluginLoaded), so a server that never calls it never pays for loading it
                {
                    PLUGIN_DATA& entry = plugin_list->plugin[plugin_list->count];
                    if (lazy_load && entry.external == UDA_PLUGIN_EXTERNAL && entry.plugin_class != UDA_PLUGIN_CLASS_DEVICE &&
                        entry.library[0] != '\0' && entry.symbol[0] != '\0') {
                        entry.status = UDA_PLUGIN_OPERATIONAL;
                        ++plugin_list->count;
                        break;
                    }
                }

                // Check this library has not already been opened: Preserve the library handle for use if already opened.

                int pluginID = -1;

                // States:
                // 1. library not opened: open library and locate symbol (Only if the Class is SERVER or FUNCTION or File)
                // 2. library opened, symbol not located: locate symbol
                // 3. library opened, symbol located: re-use

                for (int j = pluginCount; j < plugin_list->count - 1; j++) {            // External sources only
                    if (plugin_list->plugin[j].external == UDA_PLUGIN_EXTERNAL &&
                        plugin_list->plugin[j].status == UDA_PLUGIN_OPERATIONAL &&
                        plugin_list->plugin[j].pluginHandle != nullptr &&
                        STR_IEQUALS(plugin_list->plugin[j].library, plugin_list->plugin[plugin_list->count].library)) {

                        // Library may contain different symbols

                        if (STR_IEQUALS(plugin_list->plugin[j].symbol,
                                        plugin_list->plugin[plugin_list->count].symbol) &&
                            plugin_list->plugin[j].idamPlugin != nullptr) {
                            rc = 0;
                            plugin_list->plugin[plugin_list->count].idamPlugin = plugin_list->plugin[j].idamPlugin;    // re-use
                        } else {

                            // New symbol in opened library

                            if (plugin_list->plugin[plugin_list->count].plugin_class != UDA_PLUGIN_CLASS_DEVICE) {
                                rc = getPluginAddress(
                                        &plugin_list->plugin[j].pluginHandle,                // locate symbol
                                        plugin_list->plugin[j].library,
                                        plugin_list->plugin[plugin_list->count].symbol,
                                        &plugin_list->plugin[plugin_list->count].idamPlugin);
                            }
                        }

                        plugin_list->plugin[plugin_list->count].pluginHandle = plugin_list->plugin[j].pluginHandle;
                        pluginID = j;
                        break;
                    }
                }

                if (pluginID == -1) {                                    // open library and locate symbol
                    if (plugin_list->plugin[plugin_list->count].plugin_class != UDA_PLUGIN_CLASS_DEVICE) {
                        rc = getPluginAddress(&plugin_list->plugin[plugin_list->count].pluginHandle,
                                              plugin_list->plugin[plugin_list->count].library,
                                              plugin_list->plugin[plugin_list->count].symbol,
                                              &plugin_list->plugin[plugin_list->count].idamPlugin);
                    }
                }

                // Operational, or refused for its plugin ABI (kept distinct so the client is told to rebuild it)
                if (rc == 0) {
                    plugin_list->plugin[plugin_list->count].status = UDA_PLUGIN_OPERATIONAL;
                } else if (rc == UDA_PLUGIN_ABI_REFUSED) {
                    plugin_list->plugin[plugin_list->count].status = UDA_PLUGIN_ABI_REFUSED;
                }

                ++plugin_list->count;

            } while (0);
        }

    }
}
