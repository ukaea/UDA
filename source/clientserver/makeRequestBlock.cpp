#include "makeRequestBlock.h"

#include <cerrno>
#include <climits>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <boost/algorithm/string.hpp>

#if defined(__GNUC__)
#  include <unistd.h>
#endif

#if defined(__GNUC__)
#  include <libgen.h>
#endif

#include <logging/logging.h>
#include <plugins/pluginStructs.h>
#include <fmt/format.h>

#include "errorLog.h"
#include "udaDiagnostics.h"
#include "stringUtils.h"
#include "udaErrors.h"
#include "udaStructs.h"
#include "unique_resource.hpp"

#if !defined(__GNUC__) && defined(_WIN32)
#  include <direct.h>
#  define strcasecmp _stricmp
#  define strncasecmp _strnicmp
#  define getcwd _getcwd
#  define chdir _chdir
#endif

#define MAXMAPDEPTH     10  // Maximum number of chained signal name mappings (Recursive depth)
#define MAXREQDEPTH     4   // Maximum number of Device Name to Server Protocol and Host substitution

static int extract_function_name(const UDA_DIAGNOSTICS* diag, const char* str, REQUEST_DATA* request);

static int source_file_format_test(const UDA_DIAGNOSTICS* diag, const char* source, REQUEST_DATA* request, PLUGINLIST pluginList,
                                   const ENVIRONMENT* environment);

static int extract_archive(const UDA_DIAGNOSTICS* diag, REQUEST_DATA* request, int reduceSignal, const ENVIRONMENT* environment);

static int generic_request_test(const UDA_DIAGNOSTICS* diag, const char* source, REQUEST_DATA* request);

static int extract_subset(const UDA_DIAGNOSTICS* diag, REQUEST_DATA* request);

static int find_plugin_id_by_format(const char* format, const PLUGINLIST* plugin_list)
{
    for (int i = 0; i < plugin_list->count; i++) {
        if (STR_IEQUALS(plugin_list->plugin[i].format, format)) {
            return i;
        }
    }
    return -1;
}

int udaMakeRequestData(const UDA_DIAGNOSTICS* diag, REQUEST_DATA* request, PLUGINLIST pluginList, const ENVIRONMENT* environment)
{
    int ldelim;
    int err = 0;
    char work[MAXMETA];
    char work2[MAXMETA];
    unsigned short strip = 1;        // Remove enclosing quotes from name value pairs

    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Source Argument\n");

    //------------------------------------------------------------------------------
    // Always use the client's delimiting string if provided, otherwise use the default delimiter

    if ((ldelim = (int)strlen(request->api_delim)) == 0) {
        strcpy(request->api_delim, environment->api_delim);
        ldelim = (int)strlen(request->api_delim);
    }

    //------------------------------------------------------------------------------
    // Start with ignorance about which plugin to use

    request->request = REQUEST_READ_UNKNOWN;

    //------------------------------------------------------------------------------
    // Check there is something to work with!

    snprintf(work, MAXMETA, "%s%s", environment->api_archive, environment->api_delim);    // default archive
    snprintf(work2, MAXMETA, "%s%s", environment->api_device, environment->api_delim);    // default device

    LeftTrimString(request->signal);
    TrimString(request->signal);
    LeftTrimString(request->source);
    TrimString(request->source);

    bool noSource = (request->source[0] == '\0' ||                // no source
                     STR_IEQUALS(request->source, environment->api_device) ||    // default device name
                     STR_IEQUALS(request->source, work2));            // default device name + delimiting string

    if ((request->signal[0] == '\0' || STR_IEQUALS(request->signal, work)) && noSource) {
        UDA_DIAG_THROW_ERROR(diag, 999, "Neither Data Object nor Source specified!");
    }

    //------------------------------------------------------------------------------
    // Strip default device from the source if present and leading

    size_t lstr = strlen(work2);
    if (!noSource && !strncasecmp(request->source, work2, lstr)) {
        for (size_t i = 0; i < lstr; i++) {
            request->source[i] = ' ';
        }
        LeftTrimString(request->source);
    }

    //------------------------------------------------------------------------------
    // Is this server acting as an UDA Proxy? If all access requests are being re-directed then do nothing to the arguments.
    // They are just passed onwards without interpretation.

    bool isProxy = environment->server_proxy[0] != '\0';

    if (isProxy) {
        request->request = REQUEST_READ_IDAM;
    }

    //==============================================================================
    // Check if the data_source has one of these forms:
    //
    //    pulse            plasma shot number - an integer
    //    pulse/pass        include a pass or sequence number - this may be a text based component, e.g. LATEST
    //    DEVICE::pulse        prefixed by a device name
    //    DEVICE::pulse/pass
    //
    //    FORMAT::/path/to/my/file
    //      FORMAT::./path/to/my/file        use client side resolution of ./ location contained in path otherwise ignore
    //      FORMAT::../path/to/my/file        use client side resolution of ../ location
    //    FORMAT::/scratch/path/to/my/file    use client side resolution of /scratch location (change name via environment variable)
    //
    //    FORMAT::pulse        FORMAT is the default FORMAT, e.g. IDA3
    //    FORMAT::/pulse
    //    FORMAT::/pulse/pass
    //    /pulse
    //    /pulse/pass
    //
    //    DEVICE::FORMAT::/path/to/my/file    Passed on to a different UDA server without interpretation
    //    DEVICE::FORMAT::pulse

    //    /path/to/my/file.ext            use file extension 'ext' to identify the correct FORMAT if known
    //      ./path/to/my/file.ext
    //      ../path/to/my/file.ext
    //    /scratch/path/to/my/file.ext
    //
    //    PROTOCOL::server.host.name:port/U/R/L    server access requests - always requires the delimiter string element in string
    //
    //    function(arguments or name value pair list)        server side processing of data
    //    LIBRARY::function(arguments or name value pair list)    function plugin library
    //    DEVICE::function(arguments or name value pair list)    Not allowed - use DEVICE::SERVERSIDE::function()
    //
    //    DEVICE::FORMAT:: ...            If the DEVICE is not the default device, then a server protocol is invoked to pass
    //                                              the request forward (FORMAT:: ...)
    //
    // Legacy exception: treat PPF and JPF formats as server protocols => no file path expansion required and ignored
    //
    //      PPF::/ddaname/pulse/pass/userid or PPF::ddaname/pulse/pass/userid
    //    JPF::pulse or JPF::/pulse
    //
    //------------------------------------------------------------------------------
    // Scenario #1: Format or protocol or library is present - there are no delimiters in the source string

    bool isFunction = false;
    bool isFile = false;
    bool isServer = false;
    bool isForeign = false;

    char* test = strstr(request->source, request->api_delim);    // Delimiter present?
    if (test != nullptr) {
        strncpy(work2, request->source, test - request->source);
        work2[test - request->source] = '\0';
        TrimString(work2);
        strcpy(work, test + ldelim);
    } else {
        work2[0] = '\0';
        strcpy(work, request->source);
    }

    // Test for DEVICE::LIBRARY::function(argument)     - More delimiter characters present?

    char* p;
    if (test != nullptr && STR_IEQUALS(work2, environment->api_device) &&
        (p = strstr(work, request->api_delim)) != nullptr) {
        lstr = (p - work);
        strncpy(work2, work, lstr);        // Ignore the default device name - force a pass to Scenario 2
        work2[lstr] = '\0';
        TrimString(work2);
        lstr = lstr + ldelim;
        for (size_t i = 0; i < lstr; i++) {
            work[i] = ' ';
        }
        LeftTrimString(work);
    }

    bool reduceSignal;

    do {

        if (noSource) {
            // No Source
            strcpy(request->device_name, environment->api_device);    // Default Device Name
            break;
        }

        if (test == nullptr ||
            STR_IEQUALS(work2, environment->api_device)) {    // No delimiter present or default device?

            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "No device name or format or protocol or library is present\n");

            strcpy(request->device_name, environment->api_device);            // Default Device Name

            // Regular request: pulse or pulse/pass ==> Generic request

            if (generic_request_test(diag, work, request)) break;

            // Not a Server Side Function?         Note: /a/b/fun(aaa) is a (bad!)file path and fun(a/b/c) is a function

            char* p0 = strchr(work, '/');        // Path separator mixed with parenthesis?
            char* p1 = strrchr(work, '/');
            p = strchr(work, '(');
            char* p2 = strchr(work, ')');

            if (p == nullptr || p2 == nullptr || (p != nullptr && p2 == nullptr) || (p == nullptr && p2 != nullptr) ||
                (p0 != nullptr && p != nullptr && p0 < p) || (p1 != nullptr && p2 != nullptr && p1 > p2)) {

                if ((p0 != nullptr || p1 != nullptr) && (p != nullptr || p2 != nullptr)) {
                    err = 999;
                    udaDiagAddError(diag, UDA_CODE_ERROR_TYPE, "makeServerRequestBlock", err,
                                 "Source syntax: path with parenthesis () is incorrect!");
                    return err;
                }

                // Request must be a private file format. It cannot be a local/remote server protocol.

                UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "No File Format has been specified. Selecting ....\n");

                int rc = source_file_format_test(diag, request->source, request, pluginList, environment);

#ifdef JETSERVER
                if (rc < 0) {
                    strcpy(request->format, "PPF");       // Assume the Default Format (PPF?)
                    for (int i = 0; i < pluginList.count; i++) {
                        if (STR_IEQUALS(request->format, pluginList.plugin[i].format)) {
                            request->request = pluginList.plugin[i].request;
                            break;
                        }
                    }
                    test = request->source;   // No prefix nor delimiter
                    ldelim = 0;                     // No offset required
                    rc = 1;
                }
#endif

                if (rc <= 0) {
                    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "File Format NOT identified from name extension!\n");
                    UDA_DIAG_THROW_ERROR(diag, 999, "No File Format identified: Please specify.");
                }

                // Resolve any Serverside environment variables
                if (int rc_expand = udaExpandEnvironmentVariablesBounded(diag, request->path, sizeof(request->path))) {
                    return rc_expand;
                }

                UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "File Format identified from name extension!\n");
                break;

            } else {

                // Internal Server Side Function ?    A file path may contain characters ( and ) !

                if ((p = strchr(work, '(')) != nullptr && strchr(p, ')') != nullptr) {
                    strcpy(work2, &p[1]);
                    p = strchr(work2, ')');
                    p[0] = '\0';
                    LeftTrimString(work2);
                    TrimString(work2);

                    request->request = REQUEST_READ_SERVERSIDE;
                    if (int rc_name = extract_function_name(diag, work, request)) {
                        return rc_name;
                    }

                    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "**** Server Side Function ??? ****\n");

                    // Extract Name Value pairs

                    if (udaNameValuePairs(diag, work2, &request->nameValueList, strip) == -1) {
                        UDA_DIAG_THROW_ERROR(diag, 999, "Name Value pair syntax is incorrect!");
                    }

                    // Test for external library functions using the Archive name as the library name identifier

                    reduceSignal = false;
                    extract_archive(diag, request, reduceSignal, environment);

                    for (int i = 0; i < pluginList.count; i++) {
                        if (STR_IEQUALS(request->archive, pluginList.plugin[i].format)) {
                            request->request = pluginList.plugin[i].request;                // Found!
                            strcpy(request->format, pluginList.plugin[i].format);
                            break;
                        }
                    }
                    break;

                } else {
                    UDA_DIAG_THROW_ERROR(diag, 999, "No Data Access Plugin Identified!");
                }
            }

        } else {

            //---------------------------------------------------------------------------------------------------------------------
            // Scenario #2: A foreign device name or format or protocol or library is present

            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "A device name or format or protocol or library is present.\n");

            // Test for known File formats, Server protocols or Libraries or Devices

            for (int i = 0; i < pluginList.count; i++) {
                if (STR_IEQUALS(work2, pluginList.plugin[i].format)) {
                    if (pluginList.plugin[i].plugin_class != UDA_PLUGIN_CLASS_DEVICE) {
                        request->request = pluginList.plugin[i].request;        // Found
                        strcpy(request->format, pluginList.plugin[i].format);
                        if (pluginList.plugin[i].plugin_class !=
                            UDA_PLUGIN_CLASS_FILE) {            // The full file path fully resolved by the client
                            strcpy(request->path,
                                   test + ldelim);            // Complete String following :: delimiter
                            strcpy(request->file, "");                // Clean the filename
                            if (pluginList.plugin[i].plugin_class == UDA_PLUGIN_CLASS_FUNCTION) {
                                isFunction = true;
                                if (int rc_name = extract_function_name(diag, work, request)) {
                                    return rc_name;
                                }
                            }
                        } else {
#ifndef __GNUC__
                            char base[1024] = { 0 };
                            _splitpath(test + ldelim, NULL, base, NULL, NULL);
#else
                            char* base = basename(test + ldelim);
#endif
                            strcpy(request->file, base);    // Final token
                        }
                        isFile = pluginList.plugin[i].plugin_class == UDA_PLUGIN_CLASS_FILE;
                        isServer = pluginList.plugin[i].plugin_class == UDA_PLUGIN_CLASS_SERVER;
                        break;
                    } else {

                        // Registered Devices and their access Server Protocols
                        // Identify the server protocol - it must be a server protocol!
                        // Substitute the Device name with the protocol and server details

                        static int depth = 0;
                        //int id = findPluginRequestByFormat(pluginList.plugin[i].deviceProtocol, &pluginList);
                        int id = find_plugin_id_by_format(pluginList.plugin[i].deviceProtocol, &pluginList);
                        if (id >= 0 && pluginList.plugin[id].plugin_class == UDA_PLUGIN_CLASS_SERVER) {

                            snprintf(work, MAXMETA, "%s%s%s", pluginList.plugin[i].deviceProtocol, request->api_delim,
                                    pluginList.plugin[i].deviceHost);
                            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "work#1: %s\n", work);

                            if (pluginList.plugin[i].devicePort[0] != '\0') {
                                strcat(work, ":");
                                strcat(work, pluginList.plugin[i].devicePort);
                            }
                            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "work#2: %s\n", work);
                            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "test: %s\n", test);
                            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "test+ldelim: %s\n", test + ldelim);

                            if ((test + ldelim)[0] != '/') {
                                if ((test + ldelim)[0] != '\0') {
                                    strcat(work, "/");
                                    strcat(work, test + ldelim);
                                }
                                UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "work#3: %s\n", work);
                            } else {
                                strcat(work, test + ldelim);
                            }
                            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "work#4: %s\n", work);

                            if (strlen(work) >= sizeof(request->source)) {
                                UDA_DIAG_THROW_ERROR(diag, SOURCE_ARG_TOO_LONG, "The source is too long after substituting the device name!");
                            }
                            strcpy(request->source, work);
                            if (depth++ > MAXREQDEPTH) {
                                UDA_DIAG_THROW_ERROR(diag, 999, "Too many chained Device Name to Server Protocol Host subtitutions!");
                            }
                            err = udaMakeRequestData(diag, request, pluginList, environment);
                            depth--;
                            return err;
                        }
                    }
                }
            }

            // If no match was found then the prefix must be a foreign Device Name not entered into the server configuration file.
            // The request must be a generic lookup of how to access data remotely for the specified device.
            // The external server providing access to the foreign device's data will interpret the arguments

            if (request->request == REQUEST_READ_UNKNOWN) {
                UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "No plugin was identified for the format: %s\n", work2);
                isForeign = true;
                strcpy(request->device_name, work2);                // Copy the DEVICE prefix
                request->request = REQUEST_READ_GENERIC;            // The database will identify the target

                break;
            }

            // A match was found: The Source must be a format or a protocol or a library

            strcpy(request->device_name, environment->api_device);            // Default Device Name

            if (isFile) {                                    // Resolve any Serverside environment variables
                UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "File Format has been specified.\n");
                if (int rc_expand = udaExpandEnvironmentVariablesBounded(diag, request->path, sizeof(request->path))) {
                    return rc_expand;
                }
                break;
            }

            if (!isFile && !isFunction) {        // Server Protocol
                UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Server Protocol\n");
                break;
            }

            // Must be a function
            // Test syntax

            char* p0 = strchr(work, '/');        // Path separator mixed with parenthesis?
            char* p1 = strrchr(work, '/');        // Path separator mixed with parenthesis?
            p = strchr(work, '(');
            char* p2 = strchr(work, ')');

            if (p == nullptr || p2 == nullptr || (p != nullptr && p2 == nullptr) || (p == nullptr && p2 != nullptr) ||
                (p0 != nullptr && p != nullptr && p0 < p) || (p1 != nullptr && p2 != nullptr && p1 > p2)) {
                UDA_DIAG_THROW_ERROR(diag, 999, "Not a function when one is expected! - A Library plugin has been specified.");
            }

            // ToDo: Extract Data subset operations specified within the source argument

            // Extract Name Value pairs

            if ((p = strchr(work, '(')) != nullptr && strchr(p, ')') != nullptr) {
                strcpy(work, &p[1]);
                p = strrchr(work, ')');
                p[0] = '\0';
                LeftTrimString(work);
                TrimString(work);

                // Extract Name Value pairs

                if (udaNameValuePairs(diag, work, &request->nameValueList, strip) == -1) {
                    UDA_DIAG_THROW_ERROR(diag, 999, "Name Value pair syntax is incorrect!");
                }

                // ToDo: Extract Data subset operations specified as a named value pair, tagged 'subset'

            } else {
                UDA_DIAG_THROW_ERROR(diag, 999, "Function syntax error - please correct");
            }
        }
    } while (0);

    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Signal Argument\n");

    //==============================================================================
    // Check the data object (Signal) has one of these forms:
    //
    // signal
    // signal[subset]
    //
    // ARCHIVE::
    // ARCHIVE::signal
    // ARCHIVE::signal[subset]

    // function(arguments or name value pair list)
    // function(arguments or name value pair list)[subset]

    // LIBRARY::function(arguments or name value pair list)
    // LIBRARY::function(arguments or name value pair list)[subset]

    // A function is defined when the argument contains a pair of parenthesis '()' and
    // is prefixed with a recognised function library identifier - not the default Archive or Device Name.
    // These identifiers are listed in the server configuration file. The only exception to this
    // rule is when the source term is empty or is set to the default device name, then the default server-side
    // function library is assumed.

    // If no library is defined or recognised and the source term is set to a device other than the default device,
    // the selected request option is Unknown.

    // Only functions can be passed via the Signal argument without specifying a source.

    // A Function call via the source argument takes precedence over one passed in the signal argument.

    //------------------------------------------------------------------------------
    // Extract Data subset operations from the data object (signal) string

    int rc = 0;
    if ((rc = extract_subset(diag, request)) == -1) {
        UDA_DIAG_THROW_ERROR(diag, 999, "Subset operation is incorrect!");
    }

    // as at 19Apr2011 no signals recorded in the UDA database use either [ or { characters
    // there will be no confusion between subset operations and valid signal names

    if (rc == 1) {        // the subset has valid syntax so reduce the signal name by removing the subset instructions
        p = strstr(request->signal, request->subset);
        if (p != nullptr) p[0] = '\0';            // Remove subset operations from variable name
        TrimString(request->signal);
    } else {
        request->subset[0] = '\0';
        request->datasubset.nbound = 0;
    }

    //------------------------------------------------------------------------------
    // Extract the Archive Name and detach from the signal  (detachment is necessary when not passing on to another UDA server)
    // the Plugin Name is synonymous with the Archive Name and takes priority (The archive name is discarded as unimportant)

    if (request->request == REQUEST_READ_IDAM) {
        reduceSignal = false;
        err = extract_archive(diag, request, reduceSignal, environment);
    } else {
        reduceSignal = !isForeign;                // Don't detach if a foreign device
        err = extract_archive(diag, request, reduceSignal, environment);
    }
    if (request->archive[0] == '\0') {
        strcpy(request->archive, environment->api_archive);
    }

    //------------------------------------------------------------------------------
    // Extract Name Value Pairs from the data object (signal) without modifying

    // as at 22Sep2011 261 signals recorded in the UDA database used parenthesis characters so could be confused
    // with function requests. However, for all these cases a source term would be specified. No library
    // would be part of this specification so there would be no ambiguity.

    isFunction = false;

    if (!isServer && (p = strchr(request->signal, '(')) != nullptr && strchr(p, ')') != nullptr &&
        strcasecmp(request->archive, environment->api_archive) != 0) {
        strcpy(work, &p[1]);
        if ((p = strrchr(work, ')')) != nullptr) {
            p[0] = '\0';
            LeftTrimString(work);
            TrimString(work);
            isFunction = true;
            if (udaNameValuePairs(diag, work, &request->nameValueList, strip) == -1) {
                UDA_DIAG_THROW_ERROR(diag, 999, "Name Value pair syntax is incorrect!");
            }
            if (int rc_name = extract_function_name(diag, request->signal, request)) {
                return rc_name;
            }
        }
    }

    //------------------------------------------------------------------------------
    // If No Source was Specified: All requirements are contained in the signal string

    if (noSource) {
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Signal Argument - No Source\n");
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "request: %d\n", request->request);

        // If the signal could be a function call, check the archive name against the function library plugins

        if (isFunction && err == 0) {        // Test for known Function Libraries
            isFunction = false;
            for (int i = 0; i < pluginList.count; i++) {
                if (STR_IEQUALS(request->archive, pluginList.plugin[i].format)) {
                    request->request = pluginList.plugin[i].request;            // Found
                    strcpy(request->format, pluginList.plugin[i].format);
                    isFunction = (pluginList.plugin[i].plugin_class ==
                                  UDA_PLUGIN_CLASS_FUNCTION);        // Must be a known Library
                    break;
                }
            }

            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "A request: %d\n", request->request);
            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "isFunction: %d\n", isFunction);

            if (!isFunction) {                // Must be a default server-side function
                for (int i = 0; i < pluginList.count; i++) {
                    if (STR_IEQUALS(pluginList.plugin[i].symbol, "SERVERSIDE") &&
                        pluginList.plugin[i].library[0] == '\0') {
                        request->request = REQUEST_READ_SERVERSIDE;            // Found
                        strcpy(request->format, pluginList.plugin[i].format);
                        isFunction = true;
                        break;
                    }
                }
                if (!isFunction) request->function[0] = '\0';
            }

            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "B request: %d\n", request->request);

        } else {
            // Select the Generic plugin: No source => no format or protocol or library was specified.
            request->request = REQUEST_READ_GENERIC;
            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "C request: %d\n", request->request);
        }

    } else {

        // Does the data object (Signal) have the form: LIBRARY::function?
        // Exception is Serverside function

        if (isFunction && strcasecmp(request->archive, environment->api_archive) != 0) {
            int id = find_plugin_id_by_format(request->archive, &pluginList);
            if (id >= 0 && pluginList.plugin[id].plugin_class == UDA_PLUGIN_CLASS_FUNCTION &&
                strcasecmp(pluginList.plugin[id].symbol, "serverside") != 0) {
                if (request->request == REQUEST_READ_GENERIC ||
                    request->request == REQUEST_READ_UNKNOWN) {
                    request->request = pluginList.plugin[id].request;    // Found
                    strcpy(request->format, pluginList.plugin[id].format);
                    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "D request: %d\n", request->request);
                } else {
                    if (request->request != pluginList.plugin[id].request) {    // Inconsistent
                        // Let Source have priority over the Signal?
                        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Inconsistent Plugin Libraries: Source selected over Signal\n");
                    }
                }
            }
        }
    }
    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "E request: %d\n", request->request);

    //---------------------------------------------------------------------------------------------------------------------
    // MDS+ Servers ...

    // MDS+ Source naming models:    MDS+::localhost/tree/number    any source with one or more / must have a trailing number
    //                 MDS+::server/tree/number
    //                MDS+::server/path/to/data/tree/number
    //                MDS+::server/path.to.data/tree/number
    //                MDS+::/path/to/data/tree/number
    //                MDS+::/path.to.data/tree/number
    //                 MDS+::tree/number
    //                MDS+::server
    //                MDS+::

    if (request->request == REQUEST_READ_MDS && !isProxy) {

        reverseString(test + ldelim, work);            // Drop the delimiters and Reverse the Source String

        char* token;
        if ((token = strtok(work, "/")) != nullptr) {        // Tokenise
            if (IsNumber(token)) {                // This should be the tree Number otherwise only the server is passed
                reverseString(token, work2);            // Un-Reverse the token
                request->exp_number = (int)strtol(work2, nullptr, 10);    // Extract the Data Tree Number
                if ((token = strtok(nullptr, "/")) != nullptr) {
                    reverseString(token, request->file);    // This should be the Tree Name
                    work2[0] = '\0';
                    while ((token = strtok(nullptr, "/")) != nullptr) {
                        // Everything Else is the Server Host and URL Path to the Tree
                        strcat(work2, token);
                        strcat(work2, "/");
                    }
                    if (work2[0] == '/') strcpy(work2, &work2[1]);    // Drop Trailing /
                    reverseString(work2, request->server);
                    token = test + ldelim;                // Preserve Leading /
                    if (token[0] != '/' && request->server[0] == '/') {
                        request->server[0] = ' ';
                        LeftTrimString(request->server);
                    }
                } else {
                    err = 3;
                }
            } else {
                strcpy(request->server, test + ldelim);    // Server or null string (default server)
            }

        } else {
            strcpy(request->server, "");            // Default Server
        }

        if (err != 0) {
            UDA_DIAG_THROW_ERROR(diag, NO_SERVER_SPECIFIED,
                            "The MDSPlus Data Source does not comply with the naming models: server/tree/number or server/path/to/data/tree/number");
        }
    }

    //---------------------------------------------------------------------------------------------------------------------
    // UDA and WEB Servers ...      parse source modelled as: server:port/source

    if (request->request == REQUEST_READ_IDAM || request->request == REQUEST_READ_WEB) {
        strcpy(work, test + ldelim);                // Drop the delimiters

        // Isolate the Server from the source UDA::server:port/source or SSL://server:port/source

        strcpy(request->server, work);

        char* s = nullptr;
        if ((s = strstr(work, "SSL://")) != nullptr) {
            char* token;
            if ((token = strstr(s + 6, "/")) != nullptr) {
                token[0] = '\0';                // Break the String (work)
                strcpy(request->server, s);        // Extract the Server Name and Port (with SSL:// prefix)
                strcpy(request->file, token + 1);        // Extract the Source URL Argument
            }
        } else {
            char* token;
            if ((token = strstr(work, "/")) != nullptr) {
                token[0] = '\0';                        // Break the String (work)
                strcpy(request->server, work);        // Extract the Server Name and Port
                strcpy(request->file, token + 1);        // Extract the Source URL Argument
            }
        }

        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Server: %s\n", request->server);
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Source: %s\n", request->file);
    }

    //---------------------------------------------------------------------------------------------------------------------
    // SQL Servers ...

    if (request->request == REQUEST_READ_SQL) {
        strcpy(request->server, request->path);
        if ((test = strchr(request->server, '/')) != nullptr) {
            test[0] = '\0';
            strcpy(request->path, &test[1]);
        } else {
            request->path[0] = '\0';
        }
    }

    return 0;
}

int udaMakeRequestBlock(const UDA_DIAGNOSTICS* diag, REQUEST_BLOCK* request_block, PLUGINLIST pluginList, const ENVIRONMENT* environment)
{
    int rc = 0;

    for (int i = 0; i < request_block->num_requests; ++i) {
        auto request = &request_block->requests[0];
        rc = udaMakeRequestData(diag, request, pluginList, environment);
        if (rc != 0) {
            break;
        }
    }

    return rc;
}

// The name is copied to the fixed function field of the request: one that does not fit is an error, not truncated
int extract_function_name(const UDA_DIAGNOSTICS* diag, const char* str, REQUEST_DATA* request)
{
    int lstr;
    char* p;
    if (str[0] == '\0') {
        return 0;
    }
    std::string work(str);
    if ((p = strchr(work.data(), '(')) == nullptr) {
        return 0;
    }
    p[0] = '\0';
    p = strstr(work.data(), request->api_delim);
    if (p != nullptr) {
        do {
            lstr = (int)(p - work.data()) + (int)strlen(request->api_delim);
            for (int i = 0; i < lstr; i++) {
                work[i] = ' ';
            }
            TrimString(work.data());
            LeftTrimString(work.data());
        } while ((p = strstr(work.data(), request->api_delim)) != nullptr);
    }
    // strlen, not work.size(): the text was trimmed in place, which leaves the string's size unchanged
    if (strlen(work.c_str()) >= sizeof(request->function)) {
        UDA_DIAG_ADD_ERROR(diag, SIGNAL_ARG_TOO_LONG, "The Signal/Data Object Argument, the function name, is too long!");
        return SIGNAL_ARG_TOO_LONG;
    }
    strcpy(request->function, work.c_str());
    return 0;
}

#ifndef _WIN32
static int command_lines(const UDA_DIAGNOSTICS* diag, const std::string& command, size_t limit,
                         std::vector<std::string>& lines)
{
    errno = 0;
    uda::UniquePipe pipe{::popen(command.c_str(), "r")};
    if (!pipe) {
        const int error = errno;
        if (error != 0) {
            udaDiagAddError(diag, UDA_SYSTEM_ERROR_TYPE, "sourceFileFormatTest", error, "");
        }
        udaDiagAddError(diag, UDA_CODE_ERROR_TYPE, "sourceFileFormatTest", 999, "Unable to Identify the File's Format");
        return -999;
    }

    lines.clear();
    char buffer[STRING_LENGTH];
    while (lines.size() < limit && std::fgets(buffer, sizeof buffer, pipe.get()) != nullptr) {
        convertNonPrintable2(buffer);
        LeftTrimString(buffer);
        TrimString(buffer);
        lines.emplace_back(buffer);
    }
    if (std::ferror(pipe.get())) {
        udaDiagAddError(diag, UDA_CODE_ERROR_TYPE, "sourceFileFormatTest", -999, "failed to read command output");
        return -999;
    }
    return 0;
}
#endif

/**
 * returns true if a format was identified, false otherwise.
 */
int source_file_format_test(const UDA_DIAGNOSTICS* diag, const char* source, REQUEST_DATA* request, PLUGINLIST pluginList,
                            const ENVIRONMENT* environment)
{
    int rc = 0;
    const char* test;

    // .99        IDA3 file
    // .nc        netCDF4
    // .cdf        netCDF3
    // .hf        HDF
    // .jpg        Binary
    // .csv        ASCII

    // Note: On JET the default data source is PPF. This is really a server protocol and not a file format.

    //------------------------------------------------------------------------------
    // Start with ignorance about which plugin to use

    request->format[0] = '\0';
    request->file[0] = '\0';
    request->request = REQUEST_READ_UNKNOWN;

    if (source[0] == '\0') return rc;

    // Does the path contain any Illegal (or problem) characters

    if (!IsLegalFilePath((char*)source)) {
        return rc;        // Not compliant with Portable Filename character set
    }

    // Does the source have a file extension? If so choose the format using the extension, otherwise investigate the file.

    if ((test = strrchr(source, '.')) == nullptr) {

        // No extension => test the first line of file, e.g. head -c10 <file>, but both netcdf and hdf5 use the same label HDF!

#ifndef _WIN32
        std::vector<std::string> lines;
        rc = command_lines(diag, fmt::format("head -c10 {} 2>/dev/null", source), 1, lines);
        if (rc != 0) return rc;

        test = "   ";
        const std::string header = lines.empty() ? "" : lines.front();
        if (header == "CDF") {
            test = " nc";    // Legacy netCDF file
        } else if (header == "HDF") {
            // Both netCDF-4 and plain HDF5 use the HDF signature.
            const char* dump_netcdf = getenv("UDA_DUMP_NETCDF");
            if (dump_netcdf != nullptr && dump_netcdf[0] != '\0') {
                rc = command_lines(diag, fmt::format("{} -h {} 2>/dev/null | head -c10 2>/dev/null",
                                              dump_netcdf, source), 1, lines);
                if (rc != 0) return rc;

                if (lines.empty() || lines.front().empty()) {
                    test = " hf";
                } else if (lines.front() == "netcdf" || lines.front().compare(0, 7, "netcdf ") == 0) {
                    test = " nc";
                }
            }
        } else if (!header.empty()) {
            const char* dump_ida = getenv("UDA_DUMP_IDA");
            if (dump_ida != nullptr && dump_ida[0] != '\0') {
                constexpr size_t ida_header_lines = 5;
                rc = command_lines(diag, fmt::format("{} -h {} 2>/dev/null", dump_ida, source),
                                   ida_header_lines, lines);
                if (rc != 0) return rc;

                // The IDA tool reports the result of opening the file on line five.
                if (lines.size() == ida_header_lines && !lines.back().empty() &&
                    lines.back().compare(0, 14, "ida_open error") != 0) {
                    test = " 99";
                }
            }
        }

#else
        return rc;
#endif
    }

    // Select the format

    do {

        // Test against Registered File Extensions
        // TO DO: make extensions a list of valid extensions to minimise plugin duplication

        int breakAgain = 0;
        for (int i = 0; i < pluginList.count; i++) {
            if (STR_IEQUALS(&test[1], pluginList.plugin[i].extension)) {
                strcpy(request->format, pluginList.plugin[i].format);
                breakAgain = 1;
                break;
            }
        }
        if (breakAgain)break;

        // Other regular types

        if (strlen(&test[1]) == 2 && IsNumber(&test[1])) {        // an integer number?
            strcpy(request->format, "IDA3");
            break;
        }
        if (STR_IEQUALS(&test[1], "nc")) {
            strcpy(request->format, "netcdf");
            break;
        }
        if (STR_IEQUALS(&test[1], "cdf")) {
            strcpy(request->format, "netcdf");
            break;
        }
        if (STR_IEQUALS(&test[1], "hf")) {
            strcpy(request->format, "hdf5");
            break;
        }
        if (STR_IEQUALS(&test[1], "h5")) {
            strcpy(request->format, "hdf5");
            break;
        }
        if (STR_IEQUALS(&test[1], "hdf5")) {
            strcpy(request->format, "hdf5");
            break;
        }
        if (STR_IEQUALS(&test[1], "xml")) {
            strcpy(request->format, "xml");
            break;
        }
        if (STR_IEQUALS(&test[1], "csv")) {
            strcpy(request->format, "csv");
            break;
        }

        if (source[0] == '/' && source[1] != '\0' && isdigit(source[1])) {        // Default File Format?
            if (generic_request_test(diag, &source[1], request)) {        // Matches 99999/999
                request->request = REQUEST_READ_UNKNOWN;
                strcpy(request->format, environment->api_format);        // the default Server File Format
                break;
            }
        }

        return -1;        // No format identified

    } while (0);

    // Test for known registered plugins for the File's format

    for (int i = 0; i < pluginList.count; i++) {
        if (STR_IEQUALS(request->format, pluginList.plugin[i].format)) {
            rc = 1;
            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Format identified, selecting specific plugin for %s\n", request->format);
            request->request = pluginList.plugin[i].request;            // Found
            if (pluginList.plugin[i].plugin_class !=
                UDA_PLUGIN_CLASS_FILE) {                // The full file path fully resolved by the client
                strcpy(request->file, "");                        // Clean the filename
            } else {
#ifndef __GNUC__
                char base[1024] = { 0 };
                _splitpath(request->source, NULL, base, NULL, NULL);
#else
                char* base = basename(request->source);
#endif
                strcpy(request->file, base);    // Final token
            }
            break;
        }
    }

    return rc;
}

/**
 * Return true if the Generic plugin was selected, false otherwise
 */
int generic_request_test(const UDA_DIAGNOSTICS* diag, const char* source, REQUEST_DATA* request)
{
    int rc = 0;
    char* token = nullptr;
    char work[STRING_LENGTH];

    //------------------------------------------------------------------------------
    // Start with ignorance about which plugin to use

    request->format[0] = '\0';
    request->file[0] = '\0';
    request->request = REQUEST_READ_UNKNOWN;

    if (source[0] == '\0') return rc;
    if (source[0] == '/') return rc;        // Directory based data

    //------------------------------------------------------------------------------
    // Check if the source has one of these forms:

    // pulse        plasma shot number - an integer
    // pulse/pass        include a pass or sequence number - this may be a text based component, e.g. LATEST

    if (IsNumber((char*)source)) {                    // Is the source an integer number?
        rc = 1;
        request->request = REQUEST_READ_GENERIC;
        strcpy(request->path, "");                    // Clean the path
        request->exp_number = (int)strtol(source, nullptr, 10);                // Plasma Shot Number
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "exp number identified, selecting GENERIC plugin.\n");
    } else {
        strcpy(work, source);
        if ((token = strtok(work, "/")) != nullptr) {                // Tokenise the remaining string
            if (IsNumber(token)) {                        // Is the First token an integer number?
                rc = 1;
                request->request = REQUEST_READ_GENERIC;
                strcpy(request->path, "");                // Clean the path
                request->exp_number = (int)strtol(token, nullptr, 10);
                if ((token = strtok(nullptr, "/")) != nullptr) {            // Next Token
                    if (IsNumber(token)) {
                        request->pass = (int)strtol(token, nullptr, 10);            // Must be the Pass number
                    } else {
                        strcpy(request->tpass, token);            // capture anything else
                    }
                }
                UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "exp number and pass id identified, selecting GENERIC plugin.\n");
            }
        }
    }

    return rc;
}

//------------------------------------------------------------------------------
// Strip out the Archive or Plugin name from the data_object name
// syntax:    ARCHIVE::Data_OBJECT or DATA_OBJECT
//        ARCHIVE::PLUGIN::Function() or PLUGIN::Function()
// conflict:    ARCHIVE::DATA_OBJECT[::] or DATA_OBJECT[::] subsetting operations
//
// NOTE: Archive/Plugin Name should not terminate with the character [ or { when a signal begins with the
//       character ] or }. These clash with subsetting syntax.
//
// Input Argument: reduceSignal - If TRUE (1) then extract the archive name and return the data object name
//                                without the prefixed archive name.

int extract_archive(const UDA_DIAGNOSTICS* diag, REQUEST_DATA* request, int reduceSignal, const ENVIRONMENT* environment)
{
    int err = 0, test1, test2;
    int ldelim = (int)strlen(request->api_delim);
    char* test, * token, * work;

    TrimString(request->signal);

    if (request->signal[0] != '\0' && environment->server_proxy[0] == '\0') {

        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Testing for ARCHIVE::Signal\n");

        if ((test = strstr(request->signal, request->api_delim)) != nullptr) {

            if (test - request->signal >= STRING_LENGTH - 1 || strlen(test + ldelim) >= MAXMETA - 1) {
                UDA_DIAG_ADD_ERROR(diag, ARCHIVE_NAME_TOO_LONG, "The ARCHIVE Name is too long!");
                return err;
            }
            strncpy(request->archive, request->signal, test - request->signal);
            request->archive[test - request->signal] = '\0';
            TrimString(request->archive);

            // If a plugin is prefixed by the local archive name then discard the archive name
            if (reduceSignal && !strcasecmp(request->archive, environment->api_archive)) {
                request->archive[0] = '\0';
                strcpy(request->signal, &test[ldelim]);
                return extract_archive(diag, request, reduceSignal, environment);
            }

            if (!IsLegalFilePath(request->archive)) {
                request->archive[0] = '\0';
                return 0;
            }

            // Test the proposed archive name for conflict with subsetting operation

            test1 = 0;
            test2 = 0;

            if ((token = strchr(request->archive, '[')) != nullptr ||
                (token = strchr(request->archive, '{')) != nullptr) {
                test1 = (strlen(&token[1]) == 0 || IsNumber(&token[1]));
            }

            if ((token = strchr(test + ldelim, ']')) != nullptr ||
                (token = strchr(test + ldelim, '}')) != nullptr) {
                work = (char*)malloc((strlen(test + ldelim) + 1) * sizeof(char));
                strcpy(work, test + ldelim);
                work[token - (test + ldelim)] = '\0';
                test2 = (strlen(work) == 0 || IsNumber(work));
                free(work);
            }

            if (!test1 && !test2) {
                if (reduceSignal) {
                    work = (char*)malloc((strlen(test + ldelim) + 1) * sizeof(char));
                    strcpy(work, test + ldelim);
                    strcpy(request->signal, work);    // Valid Archive & signal
                    free(work);
                    TrimString(request->signal);
                }
            } else {
                request->archive[0] = '\0';            // Reset Archive
            }

            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Archive %s\n", request->archive);
            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Signal  %s\n", request->signal);
        }
    }
    return err;
}

//------------------------------------------------------------------------------
// Does the Path contain an Environment variable

// Appends the value of an environment variable to the expanded path. At the start of the path a relative value is made
// absolute. After other text an absolute value loses its leading slash, as in 2.9.3: "/mnt/$V/x" and "/mnt$V/x" with
// V=/data give "/mnt/data/x" and "/mntdata/x"
static void append_variable_value(std::string& expanded, const char* value)
{
    std::string_view text{value};
    if (expanded.empty()) {
        if (text.empty() || text.front() != '/') {
            expanded += '/';
        }
    } else if (!text.empty() && text.front() == '/') {
        text.remove_prefix(1);
    }
    expanded.append(text);
}

int udaExpandEnvironmentVariablesBounded(const UDA_DIAGNOSTICS* diag, char* path, size_t capacity)
{
    if (path == nullptr || capacity == 0) {
        return 0;
    }

    // A path with no '$' in it is not looked at, as in 2.9.3, so it is never refused for its length
    const size_t length = strnlen(path, capacity);
    if (memchr(path, '$', length) == nullptr) {
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "No embedded environment variables detected\n");
        return 0;
    }

    if (length == capacity) {
        UDA_DIAG_THROW_ERROR(diag, SOURCE_ARG_TOO_LONG, "The path is too long!");
    }

    char ocwd[STRING_LENGTH];
    if (getcwd(ocwd, STRING_LENGTH - 1) == nullptr) {    // Current Working Directory
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Unable to identify PWD!\n");
        return 0;
    }

    if (chdir(path) == 0) {            // Change to path directory
        // The Current Working Directory is now the resolved directory name
        char cwd[STRING_LENGTH];
        const bool resolved = getcwd(cwd, STRING_LENGTH - 1) != nullptr;

        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Expanding embedded environment variable:\n");
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "from: %s\n", path);
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "to: %s\n", resolved ? cwd : "");

        if (chdir(ocwd) != 0) {
            // Return to the Original WD
            UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "failed to reset working directory\n");
        }
        if (resolved) {
            if (strlen(cwd) >= capacity) {
                UDA_DIAG_THROW_ERROR(diag, SOURCE_ARG_TOO_LONG, "The path is too long!");
            }
            strcpy(path, cwd);    // The expanded path
        }
        return 0;
    }

    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "expandEnvironmentvariables: Direct substitution! \n");

    // Each '$' starts a variable name, which runs to the next '/' (or the end). A name that is empty or not set in the
    // server's environment is left as it was written
    std::string expanded;
    for (size_t i = 0; i < length;) {
        if (path[i] != '$') {
            expanded += path[i++];
            continue;
        }
        size_t end = i + 1;
        while (end < length && path[end] != '/') {
            ++end;
        }
        const std::string name(path + i + 1, end - i - 1);
        const char* value = name.empty() ? nullptr : getenv(name.c_str());
        if (value != nullptr) {
            append_variable_value(expanded, value);
        } else {
            expanded.append(path + i, end - i);
        }
        i = end;
    }

    // A result that does not fit is an error, never a truncated path: that could name a different file
    if (expanded.size() >= capacity) {
        UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "Path of %lu characters does not fit in %lu after expansion\n",
                     static_cast<unsigned long>(expanded.size()), static_cast<unsigned long>(capacity - 1));
        UDA_DIAG_THROW_ERROR(diag, SOURCE_ARG_TOO_LONG, "The path is too long after expanding environment variables!");
    }
    memcpy(path, expanded.c_str(), expanded.size() + 1);

    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Expanding to: %s\n", path);
    return 0;
}

// For callers that have no error return: the buffer is a STRING_LENGTH one. A path that would not fit is left as it was,
// and a path with no '$' in it is not looked at, so a caller that ignores errors never gets one for it
void udaExpandEnvironmentVariables(const UDA_DIAGNOSTICS* diag, char* path)
{
    udaExpandEnvironmentVariablesBounded(diag, path, STRING_LENGTH);
}

// An empty or '*' value means the bound is not given. Otherwise throws std::invalid_argument or std::out_of_range
// if the value is not a whole integer; parse_element() reports the error with the whole subset element.
OPTIONAL_LONG parse_integer(const std::string& token)
{
    std::string value = boost::trim_copy(token);
    if (value.empty() || value == "*") {
        return { .init = false, .value = 0 };
    }
    size_t idx;
    long num = std::stol(value, &idx, 10);
    if (idx != value.size()) {
        throw std::invalid_argument("not a whole integer");
    }
    return { .init = true, .value = num };
}

int parse_element(const UDA_DIAGNOSTICS* diag, SUBSET& subset, const std::string& element)
{
    std::vector<std::string> tokens;
    boost::split(tokens, element, boost::is_any_of(":"), boost::token_compress_off);

    // The arrays of the subset hold one entry per dimension: refuse a component that has no entry before writing any
    if (subset.nbound < 0 || subset.nbound >= UDA_MAX_DATA_RANK) {
        UDA_DIAG_ADD_ERROR(diag, 999, "Too many elements in subset operation");
        return 999;
    }

    int index = subset.nbound;
    strcpy(subset.operation[index], ":");
    subset.dimid[index] = index;

    try {
        switch (tokens.size()) {
            case 0:
                subset.lbindex[index] = { .init = false, .value = 0 };
                subset.ubindex[index] = { .init = false, .value = 0 };
                subset.stride[index] = { .init = false, .value = 0 };
                break;
            case 1:
                // TODO: handle non-slice operations? i.e. [>=4], etc.
                if (boost::trim_copy(tokens[0]) == "*") {
                    // all items: the same as [:]
                    subset.lbindex[index] = { .init = false, .value = 0 };
                    subset.ubindex[index] = { .init = false, .value = 0 };
                    subset.stride[index] = { .init = false, .value = 0 };
                    break;
                }
                subset.lbindex[index] = parse_integer(tokens[0]);
                if (subset.lbindex[index].value == LONG_MAX) {
                    throw std::out_of_range("index has no successor");
                }
                subset.ubindex[index] = { .init = true, .value = (subset.lbindex[index].value + 1) };
                subset.stride[index] = { .init = false, .value = 0 };
                break;
            case 2:
                subset.lbindex[index] = parse_integer(tokens[0]);
                subset.ubindex[index] = parse_integer(tokens[1]);
                subset.stride[index] = { .init = false, .value = 0 };
                break;
            case 3:
                subset.lbindex[index] = parse_integer(tokens[0]);
                subset.ubindex[index] = parse_integer(tokens[1]);
                subset.stride[index] = parse_integer(tokens[2]);
                break;
            default:
                UDA_DIAG_ADD_ERROR(diag, 999, "Invalid number of elements in subset operation");
                return 999;
        }
    } catch (const std::invalid_argument&) {
        UDA_DIAG_ADD_ERROR(diag, 999, ("Invalid integer in subset operation: " + boost::trim_copy(element)).c_str());
        return 999;
    } catch (const std::out_of_range&) {
        UDA_DIAG_ADD_ERROR(diag, 999, ("Integer out of range in subset operation: " + boost::trim_copy(element)).c_str());
        return 999;
    }

    subset.nbound += 1;

    return 0;
}

int parse_operation(const UDA_DIAGNOSTICS* diag, SUBSET& subset, const std::string& operation)
{
    //----------------------------------------------------------------------------------------------------------------------------
    // Split instructions using syntax [a:b:c, d:e:f] where [startIndex:stopIndex:stride]
    //
    // Syntax    [a]        single items at index position a
    //        [*]        all items
    //        []        all items
    //
    //        [:]        all items starting at 0
    //        [a:]        all items starting at a
    //        [a:*]        all items starting at a
    //        [a:b]        all items starting at a and ending at b
    //
    //        [a::c]        all items starting at a with stride c
    //        [a:*:c]        all items starting at a with stride c
    //        [a:b:c]        all items starting at a, ending at b with stride c

    std::vector<std::string> tokens;
    boost::split(tokens, operation, boost::is_any_of(","), boost::token_compress_off);

    for (const auto& token : tokens) {
        int rc = parse_element(diag, subset, token);
        if (rc != 0) {
            return rc;
        }
    }

    return 0;
}


//----------------------------------------------------------------------
// Parse subset instructions- [start:end:stride] or {start:end:stride}
//
// Signal should avoid using subset like components in their name

int extract_subset(const UDA_DIAGNOSTICS* diag, REQUEST_DATA* request)
{
    // Return codes:
    //
    //	1 => Valid subset
    //	0 => Not a subset operation - Not compliant with syntax
    //     -1 => Error

    request->subset[0] = '\0';
    initSubset(&request->datasubset);

    std::string signal = request->signal;

    if (signal.empty() || signal[signal.size() - 1] != ']') {
        return 0;
    }

    size_t rbracket_pos = signal.size() - 1;
    size_t lbracket_pos = signal.rfind('[', rbracket_pos);

    if (lbracket_pos == std::string::npos) {
        return 0;
    }

    std::deque<std::string> subsets = {};
    std::deque<std::string> operations = {};

    while (lbracket_pos != std::string::npos && rbracket_pos != std::string::npos) {
        if (rbracket_pos - lbracket_pos - 1 > 0) {
            std::string operation = signal.substr(lbracket_pos + 1, rbracket_pos - lbracket_pos - 1);
            operations.push_front(operation);

            std::string subset = signal.substr(lbracket_pos, rbracket_pos - lbracket_pos);
            subsets.push_front(subset);
        }

        if (lbracket_pos == 0 || signal[lbracket_pos - 1] != ']') {
            break;
        }

        rbracket_pos = lbracket_pos - 1;
        lbracket_pos = signal.rfind('[', rbracket_pos);
    }

    for (const auto& operation : operations) {
        if (parse_operation(diag, request->datasubset, operation) != 0) {
            return -1;      // parse_element has recorded the cause
        }
    }

    std::string subset = boost::join(subsets, "");
    if (subset.size() >= sizeof(request->subset)) {
        UDA_DIAG_ADD_ERROR(diag, 999, "The subset is too long");
        return -1;
    }
    strcpy(request->subset, subset.c_str());
    return 1;
}

// name value pairs take the general form: name1=value1, name2=value2, ...
// values can be enclosed in single or double quotes, or none at all.
// All enclosing quotes are optionaly removed/ignored using the 'strip' argument. Usage is always context specific.
//
// name value pair delimiter has the special case insensitive name delimiter=character
// this is searched for first then used to parse all name value pairs. The default is ','
//
// The returned value is the count of the name value pairs. If an error occurs, the returned value of the
// pair count is -1.
void freeNameValueList(NAMEVALUELIST* nameValueList)
{
    if (nameValueList->nameValue != nullptr) {
        for (int i = 0; i < nameValueList->pairCount; i++) {
            if (nameValueList->nameValue[i].pair != nullptr) free(nameValueList->nameValue[i].pair);
            if (nameValueList->nameValue[i].name != nullptr) free(nameValueList->nameValue[i].name);
            if (nameValueList->nameValue[i].value != nullptr) free(nameValueList->nameValue[i].value);
        }
    }
    free(nameValueList->nameValue);
    nameValueList->pairCount = 0;
    nameValueList->listSize = 0;
    nameValueList->nameValue = nullptr;
}

void parse_name_value(const UDA_DIAGNOSTICS* diag, const char* pair, NAMEVALUE* nameValue, unsigned short strip)
{
    int lstr;
    char* p, * copy;
    lstr = (int)strlen(pair) + 1;
    copy = (char*)malloc(lstr * sizeof(char));
    strcpy(copy, pair);
    LeftTrimString(copy);
    TrimString(copy);
    nameValue->pair = (char*)malloc(lstr * sizeof(char));
    strcpy(nameValue->pair, copy);
    LeftTrimString(nameValue->pair);
    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Pair: %s\n", pair);
    if ((p = strchr(copy, '=')) != nullptr) {
        *p = '\0';
        lstr = (int)strlen(copy) + 1;
        nameValue->name = (char*)malloc(lstr * sizeof(char));
        strcpy(nameValue->name, copy);
        lstr = (int)strlen(&p[1]) + 1;
        nameValue->value = (char*)malloc(lstr * sizeof(char));
        strcpy(nameValue->value, &p[1]);
    } else {                    // Mimic IDL keyword passing or stand alone values for placeholder substitution
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Keyword or placeholder value: %s\n", copy);
        lstr = (int)strlen(copy) + 1;
        nameValue->name = (char*)malloc(lstr * sizeof(char));
        if (copy[0] == '/') {
            strcpy(nameValue->name, &copy[1]);            // Ignore leader forward slash
            lstr = 5;
            nameValue->value = (char*)malloc(lstr * sizeof(char));
            strcpy(nameValue->value, "true");
            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Placeholder name: %s, value: %s\n", nameValue->name, nameValue->value);
        } else {
            strcpy(nameValue->name, copy);
            nameValue->value = (char*)malloc(lstr * sizeof(char));
            strcpy(nameValue->value, copy);
            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Placeholder value: %s\n", nameValue->name);
        }
    }
    LeftTrimString(nameValue->name);
    LeftTrimString(nameValue->value);
    TrimString(nameValue->name);
    TrimString(nameValue->value);
    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Name: %s     Value: %s\n", nameValue->name, nameValue->value);

    // Regardless of whether or not the Value is not enclosed in quotes, strip out a possible closing parenthesis character (seen in placeholder value substitution)
    // This would not be a valid value unless at the end of a string enclosed in quotes!
    lstr = (int)strlen(nameValue->value);
    if (lstr > 0 && nameValue->value[lstr - 1] == ')' && strchr(nameValue->value, '(') == nullptr) {
        nameValue->value[lstr - 1] = '\0';
    }
    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Name: %s     Value: %s\n", nameValue->name, nameValue->value);

    if (strip) {            // remove enclosing single or double quotes
        lstr = (int)strlen(nameValue->name);
        if (lstr > 0 && ((nameValue->name[0] == '\'' && nameValue->name[lstr - 1] == '\'') ||
                         (nameValue->name[0] == '"' && nameValue->name[lstr - 1] == '"'))) {
            nameValue->name[0] = ' ';
            nameValue->name[lstr - 1] = ' ';
            LeftTrimString(nameValue->name);
            TrimString(nameValue->name);
        }
        lstr = (int)strlen(nameValue->value);
        if (lstr > 0 && ((nameValue->value[0] == '\'' && nameValue->value[lstr - 1] == '\'') ||
                         (nameValue->value[0] == '"' && nameValue->value[lstr - 1] == '"'))) {
            nameValue->value[0] = ' ';
            nameValue->value[lstr - 1] = ' ';
            LeftTrimString(nameValue->value);
            TrimString(nameValue->value);
        }
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Name: %s     Value: %s\n", nameValue->name, nameValue->value);
    }

    free(copy);
}

int udaNameValuePairs(const UDA_DIAGNOSTICS* diag, const char* pairList, NAMEVALUELIST* nameValueList, unsigned short strip)
{
    // Ignore delimiter in anything enclosed in single or double quotes
    // Recognise /name as name=TRUE
    // if strip then remove all enclosing quotes (single or double)

    int lstr, pairCount = 0;
    char proposal, delimiter = ',', substitute = 1;
    char* p, * p2, * p3 = nullptr, * buffer, * copy;
    NAMEVALUE nameValue;
    lstr = (int)strlen(pairList);

    if (lstr == 0) return pairCount;            // Nothing to Parse

    // Placeholder substitution is neither a name-value pair nor a keyword so bypass this test
    //if (strchr(pairList, '=') == nullptr && pairList[0] != '/')
    //    return pairCount;        // Not a Name Value list or Keyword

    if (pairList[0] == '=') return -1;            // Syntax error
    if (pairList[lstr - 1] == '=') return -1;        // Syntax error

    lstr = lstr + 1;
    buffer = (char*)malloc(lstr * sizeof(char));
    copy = (char*)malloc(lstr * sizeof(char));

    strcpy(copy, pairList);        // working copy

    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Parsing name values from argument: %s\n", pairList);

    // Locate the delimiter name value pair if present - use default character ',' if not

    if ((p = strcasestr(copy, "delimiter")) != nullptr) {
        strcpy(buffer, &p[9]);
        LeftTrimString(buffer);
        if (buffer[0] == '=' && buffer[1] != '\0') {
            buffer[0] = ' ';
            LeftTrimString(buffer);        // remove whitespace
            if (strlen(buffer) >= 3 && (
                    (buffer[0] == '\'' && buffer[2] == '\'') || (buffer[0] == '"' && buffer[2] == '"'))) {
                proposal = buffer[1];        // proposal delimiter
                lstr = (int)(p - copy);
                if (lstr == 0) {            // delimiter name value pair coincident with start of list
                    delimiter = proposal;        // new delimiter
                    p3 = strchr(&p[9], delimiter);    // change delimiter to avert incorrect parse
                    if (p3 != nullptr) *p3 = '#';
                } else {
                    strncpy(buffer, copy, lstr);    // check 'delimiter' is not part of another name value pair
                    buffer[lstr] = '\0';
                    TrimString(buffer);
                    lstr = (int)strlen(buffer);
                    if (lstr > 0 && buffer[lstr - 1] == proposal) {        // must be an immediately preceeding delimiter character
                        delimiter = proposal;            // new delimiter accepted
                        p3 = strchr(&p[9], delimiter);        // change delimiter temporarily to avert incorrect parse
                        if (p3 != nullptr) *p3 = '#';
                    } else {
                        TrimString(buffer);            // Check for non alpha-numeric character
                        lstr = (int)strlen(buffer);
                        if (lstr > 0 && !isalpha(buffer[lstr - 1]) && !isdigit(buffer[lstr - 1])) {    // Probable syntax error!
                            free(buffer);
                            free(copy);
                            return -1;                // Flag an Error
                        }
                    }
                }
            }
        }
    }

    // lists are enclosed in either single or double quotes. If the list elements are
    // separated using the delimiter character, replace them with a temporary character

    lstr = lstr - 1;
    int isList = 0;
    int isListDelim = 0;
    for (int i = 0; i < lstr; i++) {
        if (copy[i] == '\'' || copy[i] == '"') {
            if (isList) {
                isList = 0;        // Switch substitution off
            } else {
                isList = 1;
            }    // Switch substitution on
        } else {
            if (isList && copy[i] == delimiter) {
                isListDelim = 1;
                copy[i] = substitute;
            }
        }
    }

    // separate each name value pair

    p = copy;
    do {
        if ((p2 = strchr(p, delimiter)) != nullptr) {
            strncpy(buffer, p, p2 - p);
            buffer[p2 - p] = '\0';
            p = p2 + 1;
        } else {
            strcpy(buffer, p);
        }

        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Parsing name value: %s\n", buffer);
        parse_name_value(diag, buffer, &nameValue, strip);
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Name %s, Value: %s\n", nameValue.name, nameValue.value);

        //if (nameValue.name != nullptr && nameValue.value != nullptr) {
        if (nameValue.name !=
            nullptr) {        // Values may be nullptr for use case where placeholder substitution is used
            pairCount++;
            if (pairCount > nameValueList->listSize) {
                nameValueList->nameValue = (NAMEVALUE*)realloc((void*)nameValueList->nameValue,
                                                               (nameValueList->listSize + 10) * sizeof(NAMEVALUE));
                nameValueList->listSize = nameValueList->listSize + 10;
            }
            nameValueList->pairCount = pairCount;
            nameValueList->nameValue[pairCount - 1] = nameValue;
        }
    } while (p2 != nullptr);

    // housekeeping

    free(buffer);
    free(copy);

    for (int i = 0; i < nameValueList->pairCount; i++) {
        if (STR_IEQUALS(nameValueList->nameValue[i].name, "delimiter")) {        // replace with correct delimiter value
            // a declaration that was not accepted as the delimiter has no '#' to replace
            p = strchr(nameValueList->nameValue[i].value, '#');
            if (p != nullptr) *p = delimiter;
            p = strrchr(nameValueList->nameValue[i].pair, '#');
            if (p != nullptr) *p = delimiter;
            break;
        }
    }

    // Replace substituted delimiters in lists

    if (isListDelim) {
        for (int i = 0; i < nameValueList->pairCount; i++) {
            if ((p = strchr(nameValueList->nameValue[i].value, substitute)) != nullptr) {
                do {
                    p[0] = delimiter;
                } while ((p = strchr(nameValueList->nameValue[i].value, substitute)) != nullptr);
            }
            if ((p = strchr(nameValueList->nameValue[i].pair, substitute)) != nullptr) {
                do {
                    p[0] = delimiter;
                } while ((p = strchr(nameValueList->nameValue[i].pair, substitute)) != nullptr);
            }
        }
    }

    return pairCount;
}

#ifndef UDA_COMMON_BUILD

// Legacy entry points: report through this library's own error stack and logger

int makeRequestData(REQUEST_DATA* request, PLUGINLIST pluginList, const ENVIRONMENT* environment)
{
    UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    return udaMakeRequestData(&diag, request, pluginList, environment);
}

int make_request_block(REQUEST_BLOCK* request_block, PLUGINLIST pluginList, const ENVIRONMENT* environment)
{
    UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    return udaMakeRequestBlock(&diag, request_block, pluginList, environment);
}

int name_value_pairs(const char* pairList, NAMEVALUELIST* nameValueList, unsigned short strip)
{
    UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    return udaNameValuePairs(&diag, pairList, nameValueList, strip);
}

void expand_environment_variables(char* path)
{
    UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    udaExpandEnvironmentVariables(&diag, path);
}

#endif // UDA_COMMON_BUILD
