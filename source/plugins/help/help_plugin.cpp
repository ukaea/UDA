#include "help_plugin.h"

#include <cstdlib>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

#ifdef __GNUC__

#  include <strings.h>

#else
#  include <winsock2.h>
#endif

#include <clientserver/initStructs.h>
#include <structures/struct.h>
#include <structures/accessors.h>
#include <clientserver/errorLog.h>
#include <logging/logging.h>
#include <plugins/udaPlugin.h>
#include <clientserver/stringUtils.h>
#include <authentication/http_client.h>
#include <version.h>
#include <fmt/format.h>

static int do_ping(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_services(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_server_metadata(IDAM_PLUGIN_INTERFACE* plugin_interface);

#ifdef OIDCAUTHENTICATION
static int do_authorisation_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
#endif

int helpPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    static short init = 0;

    //----------------------------------------------------------------------------------------
    // Standard v1 Plugin Interface

    DATA_BLOCK* data_block;
    REQUEST_DATA* request;

    if (plugin_interface->interfaceVersion > THISPLUGIN_MAX_INTERFACE_VERSION) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Plugin Interface Version Unknown to this plugin: Unable to execute the request!");
    }

    plugin_interface->pluginVersion = THISPLUGIN_VERSION;

    data_block = plugin_interface->data_block;
    request = plugin_interface->request_data;

    unsigned short housekeeping = plugin_interface->housekeeping;

    //----------------------------------------------------------------------------------------
    // Heap Housekeeping

    // Plugin must maintain a list of open file handles and sockets: loop over and close all files and sockets
    // Plugin must maintain a list of plugin functions called: loop over and reset state and free heap.
    // Plugin must maintain a list of calls to other plugins: loop over and call each plugin with the housekeeping request
    // Plugin must destroy lists at end of housekeeping

    if (housekeeping || STR_IEQUALS(request->function, "reset")) {

        if (!init) { return 0; }        // Not previously initialised: Nothing to do!
        init = 0;
        return 0;
    }

    //----------------------------------------------------------------------------------------
    // Initialise

    if (!init || STR_IEQUALS(request->function, "init")
        || STR_IEQUALS(request->function, "initialise")) {

        init = 1;
        if (STR_IEQUALS(request->function, "init") || STR_IEQUALS(request->function, "initialise")) {
            return 0;
        }
    }
    int err {0};
    if (STR_IEQUALS(request->function, "help") || request->function[0] == '\0') {
        const char* help = "\nHelp\tList of HELP plugin functions:\n\n"
                           "services()\t\tReturns a list of available services with descriptions\n"
                           "ping()\t\t\tReturn the Local Server Time in seconds and microseconds\n"
                           "servertime()\t\tReturn the Local Server Time in seconds and microseconds\n"
                           "servermetadata()\tReturn the server's compiled-in capabilities and version\n"
#ifdef OIDCAUTHENTICATION
                           "authorise()\t\tDemonstration: ask an AuthZEN policy decision point whether the token\n"
                           "\t\t\t  bearer may read IDS 'summary' (fixed request; not an access control)\n"
                           "\t\t\t  Env: UDA_HELP_AUTHZ_URL (PDP base URL), UDA_HELP_AUTHZ_CLAIM (subject claim, default email)\n"
#endif
                           "\n";
        err = setReturnDataString(data_block, help, "Help help = description of this plugin");
#ifdef OIDCAUTHENTICATION
    } else if (STR_IEQUALS(request->function, "authorise")
            || STR_IEQUALS(request->function, "authorize")) {
        err = do_authorisation_test(plugin_interface);
#endif
    } else if (STR_IEQUALS(request->function, "version")) {
        err = setReturnDataString(data_block, UDA_BUILD_VERSION, "Plugin version number");
    } else if (STR_IEQUALS(request->function, "builddate")) {
        err = setReturnDataString(data_block, __DATE__, "Plugin build date");
    } else if (STR_IEQUALS(request->function, "defaultmethod")) {
        err = setReturnDataString(data_block, THISPLUGIN_DEFAULT_METHOD, "Plugin default method");
    } else if (STR_IEQUALS(request->function, "maxinterfaceversion")) {
        err = setReturnDataIntScalar(data_block, THISPLUGIN_MAX_INTERFACE_VERSION, "Maximum Interface Version");
    } else if (STR_IEQUALS(request->function, "ping") || STR_IEQUALS(request->function, "servertime")) {
        err = do_ping(plugin_interface);
    } else if (STR_IEQUALS(request->function, "services")) {
        err = do_services(plugin_interface);
    } else if (STR_IEQUALS(request->function, "servermetadata")) {
        err = do_server_metadata(plugin_interface);
    } else {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Unknown function requested!");
    }

    return err;
}

static int do_ping(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    //----------------------------------------------------------------------------------------

    // Ping: Timing
    struct timeval serverTime;        // Local time in microseconds
    gettimeofday(&serverTime, nullptr);

    // define the returned data structure

    struct HELP_PING
    {
        unsigned int seconds;    // Server time in seconds
        unsigned int microseconds;    // Server time in microseconds
    };
    typedef struct HELP_PING HELP_PING;

    USERDEFINEDTYPE usertype;
    COMPOUNDFIELD field;

    initUserDefinedType(&usertype);            // New structure definition
    initCompoundField(&field);

    strcpy(usertype.name, "HELP_PING");
    strcpy(usertype.source, "idamServerHelp");
    usertype.ref_id = 0;
    usertype.imagecount = 0;                // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(HELP_PING);        // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;
    defineField(&field, "seconds", "Server time in seconds from the epoch start", &offset, SCALARUINT);
    addCompoundField(&usertype, field);
    defineField(&field, "microseconds", "Server inter-second time in microseconds", &offset, SCALARUINT);
    addCompoundField(&usertype, field);

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // assign the returned data structure

    auto data = (HELP_PING*)malloc(sizeof(HELP_PING));
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(HELP_PING), "HELP_PING");        // Register

    data->seconds = (unsigned int)serverTime.tv_sec;
    data->microseconds = (unsigned int)serverTime.tv_usec;

    // return to the client

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Local UDA server time");
    strcpy(data_block->data_label, "servertime");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "HELP_PING", 0);

    return 0;
}

static int do_services(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    //======================================================================================
    // Plugin functionality
    int count;
    unsigned short target;

    const char* line = "\n------------------------------------------------------\n";

    // Document is a single block of chars

    std::string doc;

    // Total Number of registered plugins available

    const ENVIRONMENT* environment = plugin_interface->environment;

    const PLUGINLIST* pluginList = plugin_interface->pluginList;

    count = 0;
    for (int i = 0; i < pluginList->count; i++) {
        if (pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
            (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
             (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
            count++;
        }
    }

    doc = fmt::format("\nTotal number of registered plugins available: {}\n", count);

    for (int j = 0; j < 5; j++) {
        count = 0;
        doc += line;
        switch (j) {
            case 0: {
                target = UDA_PLUGIN_CLASS_FILE;

                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user)) &&
                        pluginList->plugin[i].format[0] != '\0' && pluginList->plugin[i].extension[0] != '\0') {
                        count++;
                    }
                }

                doc += fmt::format("\nNumber of plugins for data file formats: {}\n\n", count);

                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user)) &&
                        pluginList->plugin[i].format[0] != '\0' && pluginList->plugin[i].extension[0] != '\0') {
                        doc += fmt::format("File format:\t\t{}\n", pluginList->plugin[i].format);
                        doc += fmt::format("Filename extension:\t{}\n", pluginList->plugin[i].extension);
                        doc += fmt::format("Description:\t\t{}\n", pluginList->plugin[i].desc);
                        doc += fmt::format("Example API call:\t{}\n\n", pluginList->plugin[i].example);
                    }
                }
                break;
            }
            case 1: {
                target = UDA_PLUGIN_CLASS_FUNCTION;
                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
                        count++;
                    }
                }
                doc += fmt::format("\nNumber of plugins for Libraries: {}\n\n", count);
                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
                        doc += fmt::format("Library name:\t\t{}\n", pluginList->plugin[i].format);
                        doc += fmt::format("Description:\t\t{}\n", pluginList->plugin[i].desc);
                        doc += fmt::format("Example API call:\t{}\n\n", pluginList->plugin[i].example);
                    }
                }
                break;
            }
            case 2: {
                target = UDA_PLUGIN_CLASS_SERVER;
                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
                        count++;
                    }
                }
                doc += fmt::format("\nNumber of plugins for Data Servers: {}\n\n", count);
                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
                        doc += fmt::format("Server name:\t\t{}\n", pluginList->plugin[i].format);
                        doc += fmt::format("Description:\t\t{}\n", pluginList->plugin[i].desc);
                        doc += fmt::format("Example API call:\t{}\n\n", pluginList->plugin[i].example);
                    }
                }
                break;
            }
            case 3: {
                target = UDA_PLUGIN_CLASS_DEVICE;
                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
                        count++;
                    }
                }
                doc += fmt::format("\nNumber of plugins for External Devices: {}\n\n", count);
                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
                        doc += fmt::format("External device name:\t{}\n", pluginList->plugin[i].format);
                        doc += fmt::format("Description:\t\t{}\n", pluginList->plugin[i].desc);
                        doc += fmt::format("Example API call:\t{}\n\n", pluginList->plugin[i].example);
                    }
                }
                break;
            }
            case 4: {
                target = UDA_PLUGIN_CLASS_OTHER;
                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
                        count++;
                    }
                }
                doc += fmt::format("\nNumber of plugins for Other data services: {}\n\n", count);
                for (int i = 0; i < pluginList->count; i++) {
                    if (pluginList->plugin[i].plugin_class == target &&
                        pluginList->plugin[i].status == UDA_PLUGIN_OPERATIONAL &&
                        (pluginList->plugin[i].is_private == UDA_PLUGIN_PUBLIC ||
                         (pluginList->plugin[i].is_private == UDA_PLUGIN_PRIVATE && !environment->external_user))) {
                        doc += fmt::format("Data service name:\t{}\n", pluginList->plugin[i].format);
                        doc += fmt::format("Description:\t\t{}\n", pluginList->plugin[i].desc);
                        doc += fmt::format("Example API call:\t{}\n\n", pluginList->plugin[i].example);
                    }
                }
                break;
            }
        }
    }

    doc += "\n\n";

    return setReturnDataString(plugin_interface->data_block, doc.c_str(), "Description of UDA data access services");
}

#ifdef OIDCAUTHENTICATION

// Test whether the token bearer is authorised by an external policy decision point (PDP),
// using the OpenID AuthZEN Access Evaluation API.
//
// A demonstration of the claims-to-PDP path, not an access control: the resource and action
// are fixed, and nothing is served or refused on the strength of the answer.
//
// Configuration (all via environment variables):
//   UDA_HELP_AUTHZ_URL   — base URL of the PDP, required.
//   UDA_HELP_AUTHZ_PATH  — endpoint path, default "/access/v1" (the IMAS AuthZEN
//                          reference server). Spec-conformant PDPs use
//                          "/access/v1/evaluation".
//   UDA_HELP_AUTHZ_CLAIM — JWT claim whose value is the AuthZEN subject id
//                          (dot-path notation supported, e.g. "realm_access.roles[0]").
//                          Defaults to "email", which the reference server expects.
//
// The request is:
//   POST {UDA_HELP_AUTHZ_URL}{UDA_HELP_AUTHZ_PATH}
//   { "subject":  { "type": "user", "id": <claim value> },
//     "resource": { "type": "IDS", "id": "summary" },
//     "action":   { "name": "can_read" },
//     "context":  { "claims": { ...the verified token's claims... } } }
//
// and the PDP answers { "decision": true | false }. Anything else — no token, a missing
// subject claim, an unreachable PDP, a malformed reply — is treated as unauthorised.
//
// Returns "authorised" or "unauthorised" as a string data block.
static int do_authorisation_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    const auto unauthorised = [&](const char* why) {
        return setReturnDataString(data_block, (std::string("unauthorised: ") + why).c_str(),
                                   "HELP authorisation check");
    };

    const char* base_env = getenv("UDA_HELP_AUTHZ_URL");
    if (!base_env || !base_env[0]) {
        return unauthorised("UDA_HELP_AUTHZ_URL not set");
    }
    std::string base_url{base_env};
    while (!base_url.empty() && base_url.back() == '/') {
        base_url.pop_back();
    }
    // /access/v1 is what the IMAS AuthZEN reference server serves. A PDP that follows the
    // AuthZEN 1.0 spec path exactly needs UDA_HELP_AUTHZ_PATH=/access/v1/evaluation.
    const char* path_env = getenv("UDA_HELP_AUTHZ_PATH");
    std::string path = (path_env && path_env[0]) ? path_env : "/access/v1";
    if (path.front() != '/') {
        path.insert(0, 1, '/');
    }
    const std::string auth_url = base_url + path;

    const char* subject_claim = getenv("UDA_HELP_AUTHZ_CLAIM");
    if (!subject_claim || !subject_claim[0]) {
        subject_claim = "email";
    }

    // A connection without a verified token has an empty claim set ("{}"), or no claim
    // set at all.
    const char* claims_ptr = authPayloadJSONString(plugin_interface);
    if (!claims_ptr || std::string_view{claims_ptr} == "{}") {
        return unauthorised("no verified token");
    }
    const std::string claims{claims_ptr};

    const char* subject_ptr = authPayloadPath(subject_claim, plugin_interface);
    if (!subject_ptr || !subject_ptr[0]) {
        return unauthorised("subject claim not found in token");
    }
    const std::string subject_id{subject_ptr};

    std::string body;
    try {
        const nlohmann::json request = {
            {"subject",  {{"type", "user"}, {"id", subject_id}}},
            {"resource", {{"type", "IDS"},  {"id", "summary"}}},
            {"action",   {{"name", "can_read"}}},
            {"context",  {{"claims", nlohmann::json::parse(claims)}}},
        };
        body = request.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    } catch (const std::exception& e) {
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "HELP::authorise: could not build the access request: %s\n", e.what());
        return unauthorised("could not build the access request");
    }

    // The PDP is a local, deployment-private endpoint, so it is reached with short
    // timeouts and without the HTTPS requirement that applies to OIDC discovery.
    // Everything else — HTTP error handling, never following a redirect with the claims
    // in the body — is shared with the OIDC fetch path.
    uda::authentication::HttpOptions opts;
    opts.connect_timeout_ms = 2000;
    opts.total_timeout_ms   = 5000;
    opts.require_https      = false;

    std::string response;
    try {
        response = uda::authentication::http_post_json(auth_url, body, opts);
    } catch (const std::exception& e) {
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "HELP::authorise: authorisation service error: %s\n", e.what());
        return unauthorised("authorisation service error");
    }

    // Only an explicit boolean true is a permit (AuthZEN: "decision" is REQUIRED, boolean).
    bool decision = false;
    try {
        const auto reply = nlohmann::json::parse(response);
        decision = reply.is_object() && reply.contains("decision")
                && reply["decision"].is_boolean() && reply["decision"].get<bool>();
    } catch (const std::exception&) {
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "HELP::authorise: authorisation service returned a non-JSON reply\n");
        return unauthorised("malformed authorisation service reply");
    }

    return setReturnDataString(data_block, decision ? "authorised" : "unauthorised",
                               "HELP authorisation check");
}

#endif // OIDCAUTHENTICATION

// What the server was built with, and its version. Deliberately nothing about how it is
// configured at run time (TLS mode, issuer, claim policy): a refused client already gets a
// specific error code, the server log has the detail, and reporting the security posture
// to any caller tells an attacker, for instance, that a server accepts any valid token.
static int do_server_metadata(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    std::string meta;

#ifdef SSLAUTHENTICATION
    meta += "tls_support=1\n";
#else
    meta += "tls_support=0\n";
#endif

#ifdef OIDCAUTHENTICATION
    meta += "oidc_support=1\n";
#else
    meta += "oidc_support=0\n";
#endif

#ifdef CAPNP_ENABLED
    meta += "capnp_enabled=1\n";
#else
    meta += "capnp_enabled=0\n";
#endif

#ifdef FATCLIENT
    meta += "fat_client=1\n";
#else
    meta += "fat_client=0\n";
#endif

#ifdef EXTERNAL_USER
    meta += "external_user_forced=1\n";
#else
    meta += "external_user_forced=0\n";
#endif

    meta += fmt::format("server_version={}\n", UDA_BUILD_VERSION);
    meta += fmt::format("plugin_interface_version={}\n", UDA_PLUGIN_INTERFACE_VERSION);

    return setReturnDataString(plugin_interface->data_block, meta.c_str(), "Server compilation flags");
}
