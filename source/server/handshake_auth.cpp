#include "handshake_auth.h"

#include <authentication/auth_error.h>
#include <authentication/auth_log.h>
#include <authentication/oidc_config.h>
#include <authentication/refusal_log.h>
#include <authentication/tls_mode.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>

#include <cstdlib>
#include <common/uda_env_options.hpp>

namespace uda::server {

using namespace uda::authentication;

// Protocol version at which CLIENTFLAG_AUTHENTICATE and the AUTHENTICATION_BLOCK were
// introduced. Clients below this version cannot carry a bearer token at all.
static constexpr int OIDC_MIN_CLIENT_PROTOCOL = 11;

namespace {

// Map AuthErrorCode to the RefusalReason used in the audit log. The token rejections are
// kept distinct here because they are what an operator acts on: an expired token means
// "get a new one", a bad issuer or audience means a misconfigured client. Each reason
// shares its suffix with the UDA error code the client receives.
RefusalReason oidc_refusal_reason(AuthErrorCode code) noexcept
{
    switch (code) {
        case AuthErrorCode::TokenMissing:      return RefusalReason::OidcTokenMissing;
        case AuthErrorCode::TokenExpired:      return RefusalReason::OidcTokenExpired;
        case AuthErrorCode::TokenBadIssuer:    return RefusalReason::OidcTokenBadIssuer;
        case AuthErrorCode::TokenBadAudience:  return RefusalReason::OidcTokenBadAudience;
        case AuthErrorCode::TokenInvalid:      return RefusalReason::OidcTokenInvalid;
        case AuthErrorCode::ClaimPolicyFailed: return RefusalReason::OidcClaimPolicyFailed;
        case AuthErrorCode::DiscoveryFailed:   return RefusalReason::OidcDiscoveryFailed;
        case AuthErrorCode::JwksFetchFailed:   return RefusalReason::OidcJwksFetchFailed;
        case AuthErrorCode::ConfigInvalid:     return RefusalReason::OidcConfigInvalid;
        case AuthErrorCode::TlsConfigInvalid:
        case AuthErrorCode::TlsHandshakeFailed:
        case AuthErrorCode::TlsHostnameMismatch:
            break; // not reachable from the OIDC gate
    }
    return RefusalReason::OidcTokenInvalid;
}

// The short token_error tag that accompanies a refusal record.
const char* token_error_tag(AuthErrorCode code) noexcept
{
    switch (code) {
        case AuthErrorCode::TokenMissing:      return "missing";
        case AuthErrorCode::TokenExpired:      return "expired";
        case AuthErrorCode::TokenBadIssuer:    return "bad_issuer";
        case AuthErrorCode::TokenBadAudience:  return "bad_audience";
        case AuthErrorCode::ClaimPolicyFailed: return "claim_policy";
        case AuthErrorCode::ConfigInvalid:
        case AuthErrorCode::DiscoveryFailed:
        case AuthErrorCode::JwksFetchFailed:   return "config";
        default:                               return "invalid";
    }
}

// Everything a refusal at this gate needs. `cfg` is the config already read for this
// request — the issuer is taken from it rather than re-reading the environment, so the
// record names the issuer that was actually used.
struct Gate {
    const CLIENT_BLOCK* client_block;
    const OidcConfig*   cfg; // may be null when the failure happened before config was read

    // Fill in the result and write the audit record. Returns the result so call sites can
    // `return gate.refuse(...)` and read as a list of policy checks.
    AuthGateResult refuse(RefusalReason reason,
                          int           error_code,
                          std::string   message,
                          const char*   token_error = "",
                          RefusalStage  stage = RefusalStage::OidcAuth) const
    {
        AuthGateResult result;
        result.failed     = true;
        result.error_code = error_code;
        result.message    = std::move(message);

        RefusalRecord rec;
        rec.stage           = stage;
        rec.reason          = reason;
        rec.uda_error_code  = error_code;
        rec.message         = result.message;
        rec.peer            = get_peer_info(INETD_SOCKET_FD);
        rec.client_version  = client_block->version;
        rec.client_username = client_block->uid;
        rec.token_error     = token_error;
        if (cfg != nullptr) {
            rec.oidc_issuer = cfg->issuer;
        }
        record_refused_request(rec);

        return result;
    }
};

} // anonymous namespace

AuthGateResult check_oidc_client_auth(
    const CLIENT_BLOCK*              client_block,
    const std::string&               auth_mode,
    uda::authentication::HttpFetcher fetcher)
{
    Gate gate{client_block, nullptr};

    // "OAUTH" is an undocumented alias kept for configurations written before the name
    // settled on OIDC.
    const bool is_oidc = (auth_mode == "OIDC" || auth_mode == "OAUTH");
    if (!is_oidc) {
        AUTH_LOG(UDA_LOG_ERROR,
            "Auth: invalid UDA_SERVER_AUTHENTICATION value '%s'; expected OIDC\n",
            auth_mode.c_str());
        return gate.refuse(RefusalReason::OidcConfigInvalid, UDA_AUTH_ERR_CONFIG_INVALID,
            "Invalid UDA_SERVER_AUTHENTICATION value '" + auth_mode + "' (expected OIDC)",
            "config");
    }

    // The auth block was introduced in protocol 11; older clients cannot carry a token.
    if (client_block->version < OIDC_MIN_CLIENT_PROTOCOL) {
        AUTH_LOG(UDA_LOG_ERROR,
            "Auth: client protocol version %d < %d — cannot carry OIDC bearer token; "
            "client must be upgraded\n",
            client_block->version, OIDC_MIN_CLIENT_PROTOCOL);
        return gate.refuse(RefusalReason::ClientProtocolTooOld, UDA_AUTH_ERR_TOKEN_MISSING,
            "OIDC authentication requires UDA client protocol version 11 or later; "
            "upgrade the UDA client library",
            "missing", RefusalStage::Protocol);
    }

    AUTH_LOG(UDA_LOG_DEBUG, "Auth: authentication block type: %u, payload length: %u\n",
             client_block->authenticationBlock.authentication_type,
             client_block->authenticationBlock.payload_length);

    if (client_block->authenticationBlock.authentication_type != UDA_AUTHENTICATION_BEARER) {
        AUTH_LOG(UDA_LOG_ERROR,
            "Auth: no bearer token from client (authentication_type=%u, expected %u=bearer)\n",
            client_block->authenticationBlock.authentication_type, UDA_AUTHENTICATION_BEARER);
        return gate.refuse(RefusalReason::OidcTokenMissing, UDA_AUTH_ERR_TOKEN_MISSING,
            "No bearer token provided; set UDA_AUTH_TOKEN on the client", "missing");
    }

    const auto* raw_payload = client_block->authenticationBlock.payload;
    const auto  raw_len     = client_block->authenticationBlock.payload_length;

    if (raw_payload == nullptr) {
        AUTH_LOG(UDA_LOG_ERROR,
            "Auth: bearer authentication_type set but payload pointer is null "
            "(payload_length=%u) — possible XDR decode failure or internal caller bug\n",
            raw_len);
        return gate.refuse(RefusalReason::OidcTokenMissing, UDA_AUTH_ERR_TOKEN_MISSING,
            "Bearer token is missing (null payload)", "missing");
    }

    // Bearer tokens are ASCII; a null byte indicates a malformed or hostile payload.
    for (unsigned int i = 0; i < raw_len; ++i) {
        if (raw_payload[i] == '\0') {
            AUTH_LOG(UDA_LOG_ERROR, "Auth: bearer token contains embedded null byte — rejected\n");
            return gate.refuse(RefusalReason::OidcTokenInvalid,
                UDA_AUTH_ERR_TOKEN_INVALID, "Bearer token contains embedded null byte", "invalid");
        }
    }

    const std::string token{reinterpret_cast<const char*>(raw_payload), raw_len};
    AUTH_LOG(UDA_LOG_DEBUG, "Auth: token validation started (payload_length=%u)\n", raw_len);

    // A bearer token on a connection without TLS has been readable by anything on the
    // network path, and anyone who read it can replay it. Refuse it unless the operator has
    // explicitly opted in (local development against a plain-TCP server). The client
    // refuses to send it in the first place; this catches older or misconfigured clients,
    // and stops a misconfigured server from quietly accepting exposed credentials.
    if (getServerTlsMode() == TlsMode::Off) {
        if (!uda::common::env_config::evaluate_bool_param("UDA_ALLOW_TOKEN_WITHOUT_TLS", false)) {
            AUTH_LOG(UDA_LOG_ERROR,
                "Auth: bearer token received over an unencrypted connection "
                "(UDA_SERVER_TLS_MODE=off) — refused. Enable TLS, or set "
                "UDA_ALLOW_TOKEN_WITHOUT_TLS=1 for local development only.\n");
            return gate.refuse(RefusalReason::OidcTokenWithoutTls, UDA_TLS_ERR_CONFIG_INVALID,
                "Bearer token refused: the connection is not encrypted (UDA_SERVER_TLS_MODE=off). "
                "Enable TLS on the server, or set UDA_ALLOW_TOKEN_WITHOUT_TLS=1 for local "
                "development only", "config");
        }
        AUTH_LOG(UDA_LOG_WARN,
            "Auth: accepting a bearer token over an unencrypted connection because "
            "UDA_ALLOW_TOKEN_WITHOUT_TLS is set — do not use this in production\n");
    }

    // Read the OIDC configuration once, and use the same object for provider selection,
    // validation and the audit record.
    AuthConfig config;
    try {
        config = AuthConfig::load();
    } catch (const std::exception& e) {
        AUTH_LOG(UDA_LOG_ERROR, "Auth: OIDC configuration is invalid: %s\n", e.what());
        return gate.refuse(RefusalReason::OidcConfigInvalid, UDA_AUTH_ERR_CONFIG_INVALID,
            std::string("OIDC configuration is invalid: ") + e.what(), "config");
    }

    AuthGateResult result;
    try {
        const OidcConfig& cfg = select_provider(config, token);
        gate.cfg = &cfg;
        result.auth_payload       = authenticate(token, cfg, fetcher);
        result.provider_name      = cfg.name;
        result.clock_skew_seconds = cfg.clock_skew_seconds;
        AUTH_LOG(UDA_LOG_INFO, "Auth: token validation succeeded (provider '%s')\n", cfg.name.c_str());
    } catch (const AuthError& e) {
        const int code = authErrorToUdaCode(e.code);
        AUTH_LOG(UDA_LOG_ERROR, "Auth: token validation failed [%d]: %s\n", code, e.what());
        return gate.refuse(oidc_refusal_reason(e.code), code, e.what(), token_error_tag(e.code));
    } catch (const std::exception& e) {
        AUTH_LOG(UDA_LOG_ERROR, "Auth: unexpected exception: %s\n", e.what());
        return gate.refuse(RefusalReason::OidcTokenInvalid, 999, e.what(), "invalid");
    }

    return result;
}

} // namespace uda::server
