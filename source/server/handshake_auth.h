#pragma once

#include <string>
#include <authentication/jwt_validation.h>
#include <clientserver/udaStructs.h>

namespace uda::server {

struct AuthGateResult {
    bool        failed    = false;
    int         error_code = 0;
    std::string message;
    uda::authentication::PayloadType auth_payload = uda::authentication::no_claims();

    // On success: the provider that verified the token, and its clock skew allowance (the
    // session must not end a moment before that provider's verifier would still accept it).
    std::string provider_name;
    int         clock_skew_seconds = 0;
};

// Validates the authentication block in client_block for the given auth_mode.
// Returns a plain result struct and does NOT manipulate the UDA error stack —
// callers (handshakeClient) translate the result into UDA_ADD_ERROR calls.
//
// The fetcher defaults (when empty) to curl_http_fetcher(provider): the provider's own CA bundle, if it has one.
// Inject a mock for unit tests.
AuthGateResult check_oidc_client_auth(
    const CLIENT_BLOCK*              client_block,
    const std::string&               auth_mode,
    uda::authentication::HttpFetcher fetcher = {});

} // namespace uda::server
