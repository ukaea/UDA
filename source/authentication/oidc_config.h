#pragma once

#include <string>
#include <vector>

namespace uda {
namespace authentication {

// OIDC configuration
// ==================
//
// A server trusts one or more identity providers (IdPs). Configure them in one of two ways:
//
//  1. A TOML file named by UDA_SERVER_AUTH_CONFIG — any number of providers. This is the
//     way to trust more than one IdP; see docs/authentication.md for the format.
//
//  2. The UDA_SERVER_OIDC_* environment variables — exactly one provider. Environment
//     variables cannot express a list cleanly, so this path never yields more than one
//     provider; use the TOML file for that.
//
// Setting UDA_SERVER_AUTH_CONFIG together with any of the per-provider variables below is
// a configuration error rather than a silent precedence rule, so an operator can never
// believe a policy is in force when another one is.
//
// Per-provider environment variables:
//   UDA_SERVER_OIDC_ISSUER           OIDC issuer URL
//   UDA_SERVER_OIDC_CLIENT_ID        OIDC client ID
//   UDA_SERVER_OIDC_AUDIENCE         Expected audience claim (optional)
//   UDA_SERVER_OIDC_JWKS_URI         Direct JWKS endpoint (skips discovery if set)
//   UDA_SERVER_OIDC_CA_BUNDLE        PEM file of the CA(s) that sign the provider's HTTPS certificate. Replaces
//                                    the system trust store for this provider's discovery and key fetches. Unset:
//                                    the system store. TOML key: ca_bundle. See below for the file case.
//   UDA_SERVER_OIDC_ALLOWED_ALGS     Comma-separated algorithm whitelist (default: RS256)
//   UDA_SERVER_OIDC_REQUIRED_CLAIMS  Semicolon-separated claim policy rules (see claim_policy.h)
//   UDA_SERVER_OIDC_VERIFY_ISSUER=1|0       (default: 1)
//   UDA_SERVER_OIDC_VERIFY_AUDIENCE=1|0     (default: 1 if audience set, else 0)
//   UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS=<n>  (default: 60)
//   UDA_SERVER_OIDC_ALLOW_NO_EXP=1|0       accept tokens that carry no `exp` claim (default: 0).
//                                  Such a token never expires, so its session lasts as long
//                                  as the connection. TOML key: allow_no_exp.
//   UDA_SERVER_OIDC_POLICY=none  — accept any valid token (no audience/claims policy);
//                                  only for development/testing; logs a warning.
//
// Legacy aliases (still accepted):
//   UDA_SERVER_KEYCLOAK_REALM        -> UDA_SERVER_OIDC_ISSUER
//   UDA_SERVER_KEYCLOAK_CLIENT_ID    -> UDA_SERVER_OIDC_CLIENT_ID
//
// Process-wide settings, environment only whichever way the providers are configured:
//   UDA_SERVER_AUTHENTICATION=OIDC   turns on bearer-token validation (OIDC is the only value)
//   UDA_SERVER_OIDC_ALLOW_HTTP=1     permit non-HTTPS JWKS/discovery URLs (testing only)
//   UDA_SERVER_OIDC_CA_BUNDLE        with UDA_SERVER_AUTH_CONFIG, the default for a provider with no ca_bundle of its
//                                    own (a provider's ca_bundle wins). Not a conflict with the file.
//   UDA_SERVER_OIDC_JWKS_CACHE_TTL   JWKS cache lifetime in seconds
//
// Note: jwt-cpp always validates exp and nbf when present in the token; there is no
// supported mechanism to disable these checks. A token with no exp is refused unless
// allow_no_exp is set. Clock skew tolerance is configurable.

// One trusted identity provider.
struct OidcConfig {
    // Label for logs and diagnostics. Defaults to the issuer.
    std::string name;

    std::string issuer;
    std::string client_id;
    std::string audience;
    std::string jwks_uri;
    // PEM file of the CA(s) trusted for this provider's HTTPS fetches; empty = the system store. validate() checks it.
    std::string ca_bundle;
    std::vector<std::string> allowed_algs = {"RS256"};

    bool verify_issuer   = true;
    bool verify_audience = false; // set to true automatically if audience is non-empty
    int  clock_skew_seconds = 60; // 0 to MAX_CLOCK_SKEW_SECONDS
    static constexpr int MAX_CLOCK_SKEW_SECONDS = 3600;

    std::string required_claims;

    // Accept a validly signed token that has no `exp` claim. Off by default: such a token
    // never expires, so the session it opens is bounded only by the connection.
    bool allow_no_exp = false;

    // Accept any validly signed token from this issuer, with no audience or claim policy.
    // Development and testing only: UDA_SERVER_OIDC_POLICY=none, or policy = "none".
    bool policy_none = false;

    // True when issuer/client_id came from legacy UDA_SERVER_KEYCLOAK_* vars.
    bool legacy_keycloak_config = false;

    // The single provider described by the UDA_SERVER_OIDC_* environment variables.
    // Throws AuthError(ConfigInvalid) for a value that cannot be read (a non-integer clock
    // skew, an unknown policy). Whether the provider as a whole is usable is validate()'s job.
    static OidcConfig from_env();

    // The one definition of a usable provider, applied however it was configured (TOML file,
    // environment, or built in code): an issuer or JWKS URI, a claim policy unless the policy
    // is explicitly "none", and required_claims that parse. `where` names the configuration
    // in the error. Throws AuthError(ConfigInvalid).
    void validate(const std::string& where) const;

    // Throws AuthError(ConfigInvalid) when ca_bundle is set but is not a readable file. The message names the path:
    // it is for the server log, never for a client.
    void validate_ca_bundle(const std::string& where) const;

    // True when tokens are checked against something beyond "validly signed by the
    // issuer": an audience that is actually verified, the legacy Keycloak client id
    // (checked as azp), or required claims. A provider without one is refused unless its
    // policy is explicitly "none".
    bool has_claim_policy() const
    {
        return (verify_audience && !audience.empty())
            || (legacy_keycloak_config && !client_id.empty())
            || has_required_claims();
    }

    // True when required_claims holds at least one rule once parsed. The raw string is not
    // the test: ";" or " " is non-empty but parses to no rules, and so checks nothing; it is
    // treated as unset, as "" is. A value that does not parse counts as present, so that
    // validate() reports it instead of the provider being quietly treated as having none.
    bool has_required_claims() const;
};

// The identity providers this server trusts.
struct AuthConfig {
    std::vector<OidcConfig> providers;

    // Where the configuration came from ("environment" or the TOML file path), for
    // diagnostics.
    std::string source;

    // The server's configuration: the TOML file named by UDA_SERVER_AUTH_CONFIG if that is
    // set, otherwise the single provider from the environment.
    // Throws AuthError(ConfigInvalid) if the configuration is unusable.
    static AuthConfig load();

    // Parse and validate a TOML auth config. `source` names it in error messages.
    // Throws AuthError(ConfigInvalid).
    static AuthConfig from_toml(const std::string& text, const std::string& source);
    static AuthConfig from_toml_file(const std::string& path);
};

} // namespace authentication
} // namespace uda
