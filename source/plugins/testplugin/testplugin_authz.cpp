// TESTPLUGIN::authorise(): a demonstration of the claims-to-policy-decision-point path, for the authentication
// end-to-end tests and the OIDC demo. It used to be HELP::authorise(); it lives here so that the default HELP plugin
// does not carry an HTTP client (libcurl) or environment variables that call out from the server. TESTPLUGIN is
// installed but not registered in the default plugin configuration.

#include "testplugin_authz.h"

#include <cstdlib>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include <authentication/http_client.h>
#include <plugins/udaPlugin.h>

// Test whether the token bearer is authorised by an external policy decision point (PDP),
// using the OpenID AuthZEN Access Evaluation API.
//
// A demonstration of the claims-to-PDP path, not an access control: the resource and action
// are fixed, and nothing is served or refused on the strength of the answer.
//
// Configuration (all via environment variables):
//   UDA_TESTPLUGIN_AUTHZ_URL   — base URL of the PDP, required.
//   UDA_TESTPLUGIN_AUTHZ_PATH  — endpoint path, default "/access/v1" (the IMAS AuthZEN
//                          reference server). Spec-conformant PDPs use
//                          "/access/v1/evaluation".
//   UDA_TESTPLUGIN_AUTHZ_CLAIM — JWT claim whose value is the AuthZEN subject id
//                          (dot-path notation supported, e.g. "realm_access.roles[0]").
//                          Defaults to "email", which the reference server expects.
//
// The request is:
//   POST {UDA_TESTPLUGIN_AUTHZ_URL}{UDA_TESTPLUGIN_AUTHZ_PATH}
//   { "subject":  { "type": "user", "id": <claim value> },
//     "resource": { "type": "IDS", "id": "summary" },
//     "action":   { "name": "can_read" },
//     "context":  { "claims": { ...the verified token's claims... } } }
//
// and the PDP answers { "decision": true | false }. Anything else — no token, a missing
// subject claim, an unreachable PDP, a malformed reply — is treated as unauthorised.
//
// Returns "authorised" or "unauthorised" as a string data block.
int testplugin_authorise(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    const auto unauthorised = [&](const char* why) {
        return setReturnDataString(data_block, (std::string("unauthorised: ") + why).c_str(),
                                   "TESTPLUGIN authorisation check");
    };

    const char* base_env = getenv("UDA_TESTPLUGIN_AUTHZ_URL");
    if (!base_env || !base_env[0]) {
        return unauthorised("UDA_TESTPLUGIN_AUTHZ_URL not set");
    }
    std::string base_url{base_env};
    while (!base_url.empty() && base_url.back() == '/') {
        base_url.pop_back();
    }
    // /access/v1 is what the IMAS AuthZEN reference server serves. A PDP that follows the
    // AuthZEN 1.0 spec path exactly needs UDA_TESTPLUGIN_AUTHZ_PATH=/access/v1/evaluation.
    const char* path_env = getenv("UDA_TESTPLUGIN_AUTHZ_PATH");
    std::string path = (path_env && path_env[0]) ? path_env : "/access/v1";
    if (path.front() != '/') {
        path.insert(0, 1, '/');
    }
    const std::string auth_url = base_url + path;

    const char* subject_claim = getenv("UDA_TESTPLUGIN_AUTHZ_CLAIM");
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
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "TESTPLUGIN::authorise: could not build the access request: %s\n", e.what());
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
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "TESTPLUGIN::authorise: authorisation service error: %s\n", e.what());
        return unauthorised("authorisation service error");
    }

    // Only an explicit boolean true is a permit (AuthZEN: "decision" is REQUIRED, boolean).
    bool decision = false;
    try {
        const auto reply = nlohmann::json::parse(response);
        decision = reply.is_object() && reply.contains("decision")
                && reply["decision"].is_boolean() && reply["decision"].get<bool>();
    } catch (const std::exception&) {
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "TESTPLUGIN::authorise: authorisation service returned a non-JSON reply\n");
        return unauthorised("malformed authorisation service reply");
    }

    return setReturnDataString(data_block, decision ? "authorised" : "unauthorised",
                               "TESTPLUGIN authorisation check");
}

