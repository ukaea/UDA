#pragma once

#include <stdexcept>
#include <string>
#include <utility>

#include "clientserver/udaErrors.h"

namespace uda {
namespace authentication {

// Typed error codes for all authentication and TLS failures.
// Used to translate C++ exceptions into UDA error-stack entries at the layer boundaries
// (initUdaClientSSL, startUdaClientSSL, startUdaServerSSL, handshakeClient).
//
// Names are subject first, then problem, and match the UDA error macro with the same
// suffix (TokenMissing <-> UDA_AUTH_ERR_TOKEN_MISSING) and, for the bearer-token gate,
// the audit reason code (OIDC_TOKEN_MISSING).
enum class AuthErrorCode {
    TokenMissing,
    ConfigInvalid,
    DiscoveryFailed,
    JwksFetchFailed,
    TokenInvalid,      // signature invalid, malformed, or otherwise unusable
    TokenExpired,      // exp in the past (or nbf in the future) beyond the clock skew
    TokenBadIssuer,    // iss does not match the configured issuer
    TokenBadAudience,  // aud does not contain the configured audience
    ClaimPolicyFailed,
    IdpUnreachable,    // discovery or JWKS endpoint unreachable, timed out, or answered 5xx
    TlsConfigInvalid,
    TlsHandshakeFailed,
    TlsHostnameMismatch,
};

class AuthError : public std::runtime_error {
public:
    const AuthErrorCode code;
    // The verified token's sub, set only by a failure that comes after the signature has been checked (a claim
    // policy failure), so that the refusal record can say whose token it was. Empty otherwise.
    std::string sub;
    AuthError(AuthErrorCode c, const std::string& msg)
        : std::runtime_error(msg), code(c) {}
    AuthError(AuthErrorCode c, const std::string& msg, std::string verified_sub)
        : std::runtime_error(msg), code(c), sub(std::move(verified_sub)) {}
};

// Map an AuthErrorCode to its stable UDA error code integer.
// Numeric values are defined in clientserver/udaErrors.h.
inline int authErrorToUdaCode(AuthErrorCode code) noexcept
{
    switch (code) {
        case AuthErrorCode::TokenMissing:        return UDA_AUTH_ERR_TOKEN_MISSING;
        case AuthErrorCode::ConfigInvalid:       return UDA_AUTH_ERR_CONFIG_INVALID;
        case AuthErrorCode::DiscoveryFailed:     return UDA_AUTH_ERR_DISCOVERY_FAILED;
        case AuthErrorCode::JwksFetchFailed:     return UDA_AUTH_ERR_JWKS_FETCH_FAILED;
        case AuthErrorCode::TokenInvalid:        return UDA_AUTH_ERR_TOKEN_INVALID;
        case AuthErrorCode::TokenExpired:        return UDA_AUTH_ERR_TOKEN_EXPIRED;
        case AuthErrorCode::TokenBadIssuer:      return UDA_AUTH_ERR_TOKEN_BAD_ISSUER;
        case AuthErrorCode::TokenBadAudience:    return UDA_AUTH_ERR_TOKEN_BAD_AUDIENCE;
        case AuthErrorCode::ClaimPolicyFailed:   return UDA_AUTH_ERR_CLAIM_POLICY_FAILED;
        case AuthErrorCode::IdpUnreachable:      return UDA_AUTH_ERR_IDP_UNREACHABLE;
        case AuthErrorCode::TlsConfigInvalid:    return UDA_TLS_ERR_CONFIG_INVALID;
        case AuthErrorCode::TlsHandshakeFailed:  return UDA_TLS_ERR_HANDSHAKE_FAILED;
        case AuthErrorCode::TlsHostnameMismatch: return UDA_TLS_ERR_HOSTNAME_MISMATCH;
    }
    return 999;
}

} // namespace authentication
} // namespace uda
