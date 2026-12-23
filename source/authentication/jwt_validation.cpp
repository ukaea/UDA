#include "jwt_validation.h"
#include "claim_policy.h"
#include "jwks_cache.h"
#include "http_client.h"
#include "auth_log.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>
// nlohmann traits, not the jwt-cpp default picojson traits: UDA already parses
// every JSON document with nlohmann, and this defines JWT_DISABLE_PICOJSON so the
// second JSON library is not compiled at all.
#include <jwt-cpp/traits/nlohmann-json/defaults.h>

namespace uda {
namespace authentication {

namespace {

using json = nlohmann::json;

std::string fetch_jwks_cached(const std::string& uri,
                              const HttpFetcher& fetcher,
                              JwksCache& cache,
                              bool force_refresh = false,
                              bool* from_cache = nullptr)
{
    if (from_cache != nullptr) {
        *from_cache = false;
    }

    if (!force_refresh) {
        std::lock_guard<std::mutex> lock(cache.mutex);
        const auto it = cache.entries.find(uri);
        if (it != cache.entries.end()) {
            const auto age = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - it->second.fetched_at).count();
            if (age < cache.ttl_seconds) {
                if (from_cache != nullptr) {
                    *from_cache = true;
                }
                return it->second.json_str;
            }
        }
    }

    // Fetch outside the lock — network I/O must not hold the mutex
    const std::string result = fetcher(uri);

    // Validate before caching: a proxy error page served with HTTP 200, say, would
    // otherwise be reused for the whole TTL and reported as a token fault each time.
    bool valid = false;
    try {
        const auto doc = json::parse(result);
        valid = doc.is_object() && doc.contains("keys") && doc["keys"].is_array();
    } catch (const std::exception&) {
    }
    if (!valid) {
        throw AuthError(AuthErrorCode::JwksFetchFailed,
            "JWKS from '" + redact_url(uri) + "' is not a JSON key set (no \"keys\" array)");
    }

    {
        std::lock_guard<std::mutex> lock(cache.mutex);
        cache.entries[uri] = {result, std::chrono::steady_clock::now()};
    }

    return result;
}

// An issuer value from an unverified token, made safe to put in an error message and the
// audit log: printable ASCII only, and bounded.
std::string describe_untrusted_issuer(const std::string& iss)
{
    constexpr std::size_t max_len = 128;
    std::string out;
    for (const char c : iss) {
        if (out.size() == max_len) {
            out += "...";
            break;
        }
        out += (c >= 0x20 && c < 0x7f) ? c : '?';
    }
    return out;
}

// jwt::decode throws its own exception types for a token that is not even structurally a
// JWT (bad base64, wrong segment count). Those are token faults, not internal errors, so
// they are classified here rather than escaping the AuthError family and surfacing to the
// client as a generic 999.
jwt::decoded_jwt<jwt::traits::nlohmann_json> decode_token(const std::string& token)
{
    try {
        return jwt::decode(token);
    } catch (const std::exception& e) {
        throw AuthError(AuthErrorCode::TokenInvalid,
            std::string("Token is not a well-formed JWT: ") + e.what());
    }
}

// Refuse, before anything is fetched, a token the server could never verify: no connection that has not
// authenticated should be able to make the server contact the identity provider with one. The algorithm must be one of
// the asymmetric algorithms the verifier supports (so "none" and the HMAC family are out), and a key id, if present,
// must be a string.
void require_verifiable_header(const jwt::decoded_jwt<jwt::traits::nlohmann_json>& decoded,
                               const std::vector<std::string>& allowed_algs)
{
    static const char* const supported[] = {"RS256", "RS384", "RS512", "ES256", "ES384", "ES512"};

    std::string alg;
    try {
        alg = decoded.has_algorithm() ? decoded.get_algorithm() : std::string();
    } catch (const std::exception&) {
        throw AuthError(AuthErrorCode::TokenInvalid, "Token header 'alg' is not a string");
    }
    // Supported, and one the provider allows. (If the provider allows none we support, the verifier reports that
    // configuration fault, so it is not hidden here as a token fault.)
    bool ok = false;
    bool any_allowed_supported = false;
    for (const char* name : supported) {
        const bool allowed = std::find(allowed_algs.begin(), allowed_algs.end(), name) != allowed_algs.end();
        any_allowed_supported = any_allowed_supported || allowed;
        ok = ok || (alg == name && allowed);
    }
    if (!ok && !any_allowed_supported) {
        ok = true; // let the verifier report the configuration
    }
    if (!ok) {
        throw AuthError(AuthErrorCode::TokenInvalid,
            "Token signing algorithm '" + describe_untrusted_issuer(alg) + "' is not supported");
    }

    if (decoded.has_key_id()) {
        try {
            (void)decoded.get_key_id();
        } catch (const std::exception&) {
            throw AuthError(AuthErrorCode::TokenInvalid, "Token header 'kid' is not a string");
        }
    }
}

// The token's iss, before its signature has been checked, or nullopt if it has none.
// Only ever compared against configured issuers: never fetched from, never trusted.
std::optional<std::string> unverified_issuer(const jwt::decoded_jwt<jwt::traits::nlohmann_json>& decoded)
{
    if (!decoded.has_issuer()) {
        return std::nullopt;
    }
    try {
        return decoded.get_issuer();
    } catch (const std::exception&) {
        throw AuthError(AuthErrorCode::TokenInvalid, "Token 'iss' claim is not a string");
    }
}

// True when any string in the claims, a value or an object key at any depth, contains a NUL. C plugins read claim text
// as C strings, so "admin\0x" would be "admin" to them and "admin\0x" to the claim matcher.
bool contains_nul(const json& value)
{
    if (value.is_string()) {
        return value.get_ref<const std::string&>().find('\0') != std::string::npos;
    }
    if (value.is_object()) {
        for (const auto& [name, member] : value.items()) {
            if (name.find('\0') != std::string::npos || contains_nul(member)) {
                return true;
            }
        }
    } else if (value.is_array()) {
        for (const auto& element : value) {
            if (contains_nul(element)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

// -------------------------------------------------------------------------
// curl_http_fetcher — the OIDC discovery/JWKS policy over the shared http_get, with the provider's CA bundle

HttpFetcher curl_http_fetcher(const OidcConfig& cfg, std::function<long long()> remaining_ms)
{
    HttpOptions options; // defaults are the OIDC discovery/JWKS policy
    options.ca_bundle = cfg.ca_bundle;
    options.abandon_lookup = true; // a server that cannot reach the provider refuses the client and ends
    return [options, remaining_ms = std::move(remaining_ms)](const std::string& url) {
        HttpOptions request = options;
        if (const long long left = remaining_ms ? remaining_ms() : -1; left >= 0) {
            if (left == 0) { // 0 would mean "no timeout" to libcurl
                throw AuthError(AuthErrorCode::IdpUnreachable, "No time left to fetch '" + redact_url(url) + "'");
            }
            request.total_timeout_ms = static_cast<long>(std::min<long long>(left, request.total_timeout_ms));
        }
        return http_get(url, request);
    };
}

// -------------------------------------------------------------------------
// TokenVerifier — resolves JWKS URI and verifies tokens

namespace detail {

// True when the payload carries an `exp` that make_auth_session will turn into an expiry.
static bool has_usable_exp(const PayloadType& claims)
{
    const auto it = claims.find("exp");
    if (it == claims.end() || !it->is_number()) {
        return false;
    }
    const double value = it->get<double>();
    return std::isfinite(value) && value > 0
        && value < static_cast<double>(std::numeric_limits<std::time_t>::max());
}


// jwt-cpp turns exp, nbf and iat into std::chrono time points when it verifies them, scaling seconds up to the clock's
// tick (nanoseconds on Linux, microseconds with libc++) in a 64-bit integer. A value beyond about 290 years from the
// epoch overflows that, which is undefined behaviour, and the claim is under the token issuer's control. Anything this
// far out is not a real date, so refuse it before jwt-cpp sees it. 9e9 seconds is the year 2255, inside every clock.
constexpr double MAX_DATE_CLAIM_SECONDS = 9.0e9;

// Throws TokenInvalid (704) if exp, nbf or iat is a number too large, in either direction, to be converted safely.
// Claims that are not numbers are left to jwt-cpp, which reports them.
static void require_dates_in_range(const PayloadType& claims)
{
    for (const char* name : {"exp", "nbf", "iat"}) {
        const auto it = claims.find(name);
        if (it == claims.end() || !it->is_number()) {
            continue;
        }
        const double value = it->get<double>();
        if (!std::isfinite(value) || std::fabs(value) > MAX_DATE_CLAIM_SECONDS) {
            throw AuthError(AuthErrorCode::TokenInvalid,
                std::string("Token claim '") + name + "' is outside the range of dates the server supports");
        }
    }
}

class TokenVerifier {
public:
    TokenVerifier(const OidcConfig& cfg, const HttpFetcher& fetcher, JwksCache& cache)
        : cfg_(cfg), fetcher_(fetcher), cache_(cache)
    {
        if (!cfg_.jwks_uri.empty()) {
            jwks_uri_ = cfg_.jwks_uri;
            AUTH_LOG(UDA_LOG_DEBUG, "Auth: using configured JWKS URI %s\n", jwks_uri_.c_str());
            return;
        }

        if (cfg_.issuer.empty()) {
            throw AuthError(AuthErrorCode::ConfigInvalid,
                "OIDC issuer is not configured; set UDA_SERVER_OIDC_ISSUER "
                "(or legacy UDA_SERVER_KEYCLOAK_REALM)");
        }

        const std::string discovery_url = cfg_.issuer + "/.well-known/openid-configuration";

        // Check discovery cache before fetching (jwks_uri is stable for the life of the process)
        {
            std::lock_guard<std::mutex> lock(cache_.mutex);
            const auto it = cache_.discovery_uris.find(discovery_url);
            if (it != cache_.discovery_uris.end()) {
                jwks_uri_ = it->second;
                AUTH_LOG(UDA_LOG_DEBUG,
                    "Auth: using cached JWKS URI from discovery: %s\n", jwks_uri_.c_str());
                return;
            }
        }

        AUTH_LOG(UDA_LOG_DEBUG, "Auth: fetching OIDC discovery from %s\n", discovery_url.c_str());

        json discovery;
        try {
            discovery = json::parse(fetcher_(discovery_url));
        } catch (const AuthError& e) {
            // The shared HTTP layer reports a failed transfer as JwksFetchFailed; here the
            // request that failed was the discovery document. IdpUnreachable passes through
            // unchanged: it means the same thing whichever document was being fetched.
            if (e.code == AuthErrorCode::JwksFetchFailed) {
                throw AuthError(AuthErrorCode::DiscoveryFailed,
                    std::string("OIDC discovery failed: ") + e.what());
            }
            throw;
        } catch (const std::exception& e) {
            throw AuthError(AuthErrorCode::DiscoveryFailed,
                std::string("OIDC discovery failed: ") + e.what());
        }

        // Check the shape before reading fields: nlohmann throws type_error for a
        // non-object document or a non-string field, and that would escape the AuthError
        // family as a generic 999 instead of a discovery failure.
        if (!discovery.is_object()) {
            throw AuthError(AuthErrorCode::DiscoveryFailed,
                "OIDC discovery document from '" + redact_url(discovery_url) + "' is not a JSON object");
        }
        if (cfg_.verify_issuer && discovery.contains("issuer")) {
            if (!discovery["issuer"].is_string()) {
                throw AuthError(AuthErrorCode::DiscoveryFailed,
                    "OIDC discovery document 'issuer' field is not a string");
            }
            const std::string disc_issuer = discovery["issuer"].get<std::string>();
            if (disc_issuer != cfg_.issuer) {
                throw AuthError(AuthErrorCode::ConfigInvalid,
                    "OIDC discovery issuer mismatch: configured '" + cfg_.issuer +
                    "' but discovery returned '" + disc_issuer + "'");
            }
        }

        const auto jwks_it = discovery.find("jwks_uri");
        if (jwks_it != discovery.end() && jwks_it->is_string()) {
            jwks_uri_ = jwks_it->get<std::string>();
        }
        if (jwks_uri_.empty()) {
            throw AuthError(AuthErrorCode::DiscoveryFailed,
                "OIDC discovery document has no string jwks_uri field");
        }
        AUTH_LOG(UDA_LOG_DEBUG, "Auth: resolved JWKS URI: %s\n", jwks_uri_.c_str());

        {
            std::lock_guard<std::mutex> lock(cache_.mutex);
            cache_.discovery_uris[discovery_url] = jwks_uri_;
        }
    }

    // Verify token; returns decoded payload map.
    // On an unknown key id, refreshes the JWKS once and retries — this is what makes
    // issuer key rotation transparent. Never logs or exposes the raw token.
    [[nodiscard]] PayloadType verify_token(const std::string& token) const
    {
        const auto decoded = decode_token(token);

        // Without a key id the only usable key is a JWKS's sole key (some providers omit
        // kid when they publish just one). verify_with_jwks handles that case; refreshing
        // cannot help it, so a kid-less token never takes the rotation retry below.
        const bool has_kid = decoded.has_key_id();
        std::string kid;
        if (has_kid) {
            // get_key_id() throws std::bad_cast for a non-string kid; that is a token fault.
            try {
                kid = decoded.get_key_id();
            } catch (const std::exception&) {
                throw AuthError(AuthErrorCode::TokenInvalid, "Token header 'kid' is not a string");
            }
        }

        std::string jwks_json;
        bool from_cache = false;
        try {
            jwks_json = fetch_jwks_cached(jwks_uri_, fetcher_, cache_, false, &from_cache);
        } catch (const AuthError&) {
            throw;
        } catch (const std::exception& e) {
            throw AuthError(AuthErrorCode::JwksFetchFailed,
                std::string("JWKS fetch failed: ") + e.what());
        }

        try {
            return verify_with_jwks(decoded, jwks_json);
        } catch (const AuthError&) {
            throw;
        } catch (const jwt::error::claim_not_present_exception&) {
            if (!has_kid) {
                throw AuthError(AuthErrorCode::TokenInvalid,
                    "Token header has no 'kid'; cannot select a signing key from the issuer's JWKS");
            }
            // A key set fetched a moment ago cannot be out of date: re-fetching it would only let a token with a made-up
            // key id cost the identity provider another request.
            if (!from_cache) {
                throw AuthError(AuthErrorCode::TokenInvalid,
                    "Token key id '" + describe_untrusted_issuer(kid) + "' is not present in the issuer's JWKS");
            }
            // The key id is absent from the cached key set — the issuer has most likely
            // rotated its signing keys. Refresh once and retry.
            AUTH_LOG(UDA_LOG_DEBUG,
                "Auth: key id not found in cached JWKS, refreshing (possible key rotation)\n");
        } catch (const std::exception& e) {
            // The key set parsed, but its key material could not be used (bad modulus,
            // unconvertible x5c, ...). That is an issuer-side fault, not the client's.
            throw AuthError(AuthErrorCode::JwksFetchFailed,
                std::string("Issuer JWKS key material is unusable: ") + e.what());
        }

        std::string fresh;
        try {
            fresh = fetch_jwks_cached(jwks_uri_, fetcher_, cache_, true);
        } catch (const AuthError&) {
            throw;
        } catch (const std::exception& e) {
            throw AuthError(AuthErrorCode::JwksFetchFailed,
                std::string("JWKS refresh failed: ") + e.what());
        }

        try {
            return verify_with_jwks(decoded, fresh);
        } catch (const AuthError&) {
            throw;
        } catch (const jwt::error::claim_not_present_exception&) {
            throw AuthError(AuthErrorCode::TokenInvalid,
                "Token key id '" + describe_untrusted_issuer(kid) + "' is not present in the issuer's JWKS");
        } catch (const std::exception& e) {
            throw AuthError(AuthErrorCode::JwksFetchFailed,
                std::string("Issuer JWKS key material is unusable: ") + e.what());
        }
    }

private:
    // Map a jwt-cpp verification failure onto a typed AuthErrorCode. The distinction
    // matters operationally: "your token expired" and "bad signature" call for very
    // different responses, and they end up in different refused_requests.log reason codes.
    [[nodiscard]] AuthErrorCode classify_verification_error(
        const std::error_code& ec,
        const jwt::decoded_jwt<jwt::traits::nlohmann_json>& decoded) const
    {
        using jwt::error::token_verification_error;

        if (ec == token_verification_error::token_expired) {
            return AuthErrorCode::TokenExpired;
        }
        if (ec == token_verification_error::audience_missmatch) {
            return AuthErrorCode::TokenBadAudience;
        }
        // A claim mismatch is reported generically, so check whether it was the issuer.
        if (ec == token_verification_error::claim_value_missmatch ||
            ec == token_verification_error::missing_claim) {
            if (cfg_.verify_issuer && !cfg_.issuer.empty()) {
                // get_issuer() throws std::bad_cast for a non-string iss: also a bad issuer.
                bool issuer_ok = false;
                try {
                    issuer_ok = decoded.has_issuer() && decoded.get_issuer() == cfg_.issuer;
                } catch (const std::exception&) {
                }
                if (!issuer_ok) {
                    return AuthErrorCode::TokenBadIssuer;
                }
            }
        }
        return AuthErrorCode::TokenInvalid;
    }

    // Verify decoded token against a given JWKS JSON string.
    // Throws AuthError(ConfigInvalid) for bad algorithm config and a classified
    // AuthError for claim/signature failures. Lets jwt-cpp's claim_not_present_exception
    // escape so that verify_token can retry against a refreshed key set.
    [[nodiscard]] PayloadType verify_with_jwks(
        const jwt::decoded_jwt<jwt::traits::nlohmann_json>& decoded,
        const std::string& jwks_json) const
    {
        // get_jwk throws claim_not_present_exception when the key id is absent; that is
        // the rotation signal verify_token retries on. A token without a kid can only use
        // the key set's sole key; anything else throws the same exception.
        // verify_token has already rejected a non-string kid.
        const std::string kid_label = decoded.has_key_id() ? decoded.get_key_id() : "<none>";
        const auto jwk = [&] {
            if (decoded.has_key_id()) {
                return jwt::parse_jwks(jwks_json).get_jwk(decoded.get_key_id());
            }
            const auto keys = json::parse(jwks_json).at("keys");
            if (keys.size() != 1) {
                throw jwt::error::claim_not_present_exception();
            }
            return jwt::parse_jwk(keys[0].dump());
        }();
        AUTH_LOG(UDA_LOG_DEBUG, "Auth: JWK key found (kid=%s)\n", kid_label.c_str());

        std::string pub_key_pem;
        if (jwk.has_x5c()) {
            const auto x5c = jwk.get_x5c_key_value();
            AUTH_LOG(UDA_LOG_DEBUG, "Auth: using x5c component for signature verification\n");
            pub_key_pem = jwt::helper::convert_base64_der_to_pem(x5c);
        } else if (jwk.has_jwk_claim("n") && jwk.has_jwk_claim("e")) {
            AUTH_LOG(UDA_LOG_DEBUG, "Auth: using RSA n+e components for signature verification\n");
            const auto modulus  = jwk.get_jwk_claim("n").as_string();
            const auto exponent = jwk.get_jwk_claim("e").as_string();
            pub_key_pem = jwt::helper::create_public_key_from_rsa_components(modulus, exponent);
        } else if (jwk.has_jwk_claim("x") && jwk.has_jwk_claim("y")) {
            AUTH_LOG(UDA_LOG_DEBUG, "Auth: using EC x+y components for signature verification\n");
            const auto curve = jwk.has_jwk_claim("crv") ? jwk.get_jwk_claim("crv").as_string() : "";
            const auto x     = jwk.get_jwk_claim("x").as_string();
            const auto y     = jwk.get_jwk_claim("y").as_string();
            pub_key_pem = jwt::helper::create_public_key_from_ec_components(curve, x, y);
        } else {
            throw AuthError(AuthErrorCode::TokenInvalid,
                "JWKS entry for kid '" + kid_label +
                "' has no usable key material (expected x5c, RSA n/e, or EC x/y)");
        }

        const auto leeway = static_cast<size_t>(
            cfg_.clock_skew_seconds > 0 ? cfg_.clock_skew_seconds : 0);
        auto verifier = jwt::verify().leeway(leeway);

        // jwt-cpp always validates exp and nbf when present — this is correct behaviour
        // and there is no supported way to disable it.

        // An algorithm whose constructor rejects this key (e.g. RS256 given an EC key) is
        // skipped rather than aborting verification, so a mixed RS/ES allow-list works.
        bool any_supported = false;
        bool any_alg       = false;
        std::string key_errors;
        const auto allow = [&](const std::string& alg, auto make) {
            any_supported = true;
            try {
                verifier.allow_algorithm(make());
                any_alg = true;
            } catch (const std::exception& e) {
                AUTH_LOG(UDA_LOG_DEBUG, "Auth: %s cannot use this key: %s\n", alg.c_str(), e.what());
                key_errors += (key_errors.empty() ? "" : "; ") + alg + ": " + e.what();
            }
        };
        for (const auto& alg : cfg_.allowed_algs) {
            if      (alg == "RS256") { allow(alg, [&] { return jwt::algorithm::rs256(pub_key_pem, "", "", ""); }); }
            else if (alg == "RS384") { allow(alg, [&] { return jwt::algorithm::rs384(pub_key_pem, "", "", ""); }); }
            else if (alg == "RS512") { allow(alg, [&] { return jwt::algorithm::rs512(pub_key_pem, "", "", ""); }); }
            else if (alg == "ES256") { allow(alg, [&] { return jwt::algorithm::es256(pub_key_pem, "", "", ""); }); }
            else if (alg == "ES384") { allow(alg, [&] { return jwt::algorithm::es384(pub_key_pem, "", "", ""); }); }
            else if (alg == "ES512") { allow(alg, [&] { return jwt::algorithm::es512(pub_key_pem, "", "", ""); }); }
            else {
                AUTH_LOG(UDA_LOG_WARN,
                    "Auth: unsupported algorithm '%s' in UDA_SERVER_OIDC_ALLOWED_ALGS "
                    "(supported: RS256, RS384, RS512, ES256, ES384, ES512)\n", alg.c_str());
            }
        }
        if (!any_supported) {
            throw AuthError(AuthErrorCode::ConfigInvalid,
                "No supported algorithms configured in UDA_SERVER_OIDC_ALLOWED_ALGS; "
                "supported: RS256, RS384, RS512, ES256, ES384, ES512");
        }
        if (!any_alg) {
            throw AuthError(AuthErrorCode::TokenInvalid,
                "JWKS key for kid '" + kid_label +
                "' is not usable with any allowed algorithm (" + key_errors + ")");
        }

        if (cfg_.verify_issuer && !cfg_.issuer.empty()) {
            verifier.with_issuer(cfg_.issuer);
        }
        if (cfg_.verify_audience && !cfg_.audience.empty()) {
            verifier.with_audience(cfg_.audience);
        }

        // Before jwt-cpp converts the dates: see require_dates_in_range.
        require_dates_in_range(decoded.get_payload_json());

        // Use the error_code overload so the failure can be classified rather than
        // flattened into one opaque exception.
        std::error_code ec;
        verifier.verify(decoded, ec);
        if (ec) {
            throw AuthError(classify_verification_error(ec, decoded), ec.message());
        }
        AUTH_LOG(UDA_LOG_DEBUG, "Auth: JWT signature and claims verified\n");

        // The claims are the payload exactly as signed, with their JSON types intact.
        // jwt-cpp has already parsed it into this form; take that rather than parsing the
        // base64-decoded text a second time.
        PayloadType claims = decoded.get_payload_json();
        if (!claims.is_object()) {
            throw AuthError(AuthErrorCode::TokenInvalid, "Token payload is not a JSON object");
        }
        // jwt-cpp validates exp only when present. Without a usable one the token never
        // expires and the session it opens lasts as long as the connection. "Usable" means
        // what make_auth_session (auth_session.cpp) accepts: a finite, positive number within
        // time_t range. The is_number() test is deliberate belt-and-braces ahead of get<double>().
        if (!cfg_.allow_no_exp && !has_usable_exp(claims)) {
            throw AuthError(AuthErrorCode::TokenInvalid,
                "Token has no usable 'exp' (expiry) claim; the server refuses tokens that never "
                "expire. Set allow_no_exp = true for this provider (or UDA_SERVER_OIDC_ALLOW_NO_EXP=1 "
                "when configured from the environment) to accept them");
        }
        return claims;
    }

    const OidcConfig& cfg_;
    const HttpFetcher& fetcher_;
    JwksCache& cache_;
    std::string jwks_uri_;
};

} // namespace detail

// -------------------------------------------------------------------------
// authenticate_impl — shared implementation used by both public overloads

static PayloadType authenticate_impl(const std::string& token,
                                     const OidcConfig& cfg,
                                     const HttpFetcher& fetcher,
                                     JwksCache& cache)
{
    if (token.empty()) {
        throw AuthError(AuthErrorCode::TokenMissing,
            "Authentication is enabled but no bearer token was provided");
    }

    // AuthConfig::load has already validated a server's providers; this covers a config
    // built any other way, with the same rules.
    cfg.validate(cfg.name.empty() ? std::string("OIDC configuration") : "provider '" + cfg.name + "'");

    if (cfg.legacy_keycloak_config) {
        AUTH_LOG(UDA_LOG_DEBUG,
            "Auth: using legacy Keycloak env var config; "
            "prefer UDA_SERVER_OIDC_ISSUER / UDA_SERVER_OIDC_CLIENT_ID\n");
    }

    // validate() has refused a provider with no claim policy unless the policy is "none".
    if (!cfg.has_claim_policy()) {
        AUTH_LOG(UDA_LOG_WARN,
            "Auth: claim policy is 'none' for provider '%s' (UDA_SERVER_OIDC_POLICY=none, or "
            "policy = \"none\" in the auth config) — any valid token from the issuer will be "
            "accepted without audience or claim checks. Not recommended for production.\n",
            cfg.name.c_str());
    }

    AUTH_LOG(UDA_LOG_DEBUG,
        "Auth: OIDC issuer=%s client_id=%s audience=%s verify_issuer=%d "
        "verify_audience=%d leeway=%ds\n",
        cfg.issuer.c_str(), cfg.client_id.c_str(), cfg.audience.c_str(),
        cfg.verify_issuer, cfg.verify_audience, cfg.clock_skew_seconds);

    // Whatever else is configured, a token that is not a well-formed JWT with a supported algorithm costs no fetch
    require_verifiable_header(decode_token(token), cfg.allowed_algs);

    // A token from another issuer is refused here, on its unverified iss, before discovery
    // or the key set is fetched: its key id means nothing to this issuer, and looking it up
    // would report the wrong fault. The issuer is checked again, against the verified
    // claims, after the signature.
    if (cfg.verify_issuer && !cfg.issuer.empty()) {
        const auto iss = unverified_issuer(decode_token(token));
        if (!iss) {
            throw AuthError(AuthErrorCode::TokenBadIssuer, "Token has no issuer (iss) claim");
        }
        if (*iss != cfg.issuer) {
            throw AuthError(AuthErrorCode::TokenBadIssuer,
                "Token issuer '" + describe_untrusted_issuer(*iss) +
                "' does not match the configured issuer '" + cfg.issuer + "'");
        }
    }

    const detail::TokenVerifier ctx(cfg, fetcher, cache);
    PayloadType payload = ctx.verify_token(token);

    if (contains_nul(payload)) {
        throw AuthError(AuthErrorCode::TokenInvalid, "token claims contain a NUL character");
    }

    // Legacy Keycloak azp == client_id check when no required_claims rule is set
    const bool has_legacy_azp = cfg.legacy_keycloak_config && !cfg.client_id.empty();
    if (has_legacy_azp && !cfg.has_required_claims()) {
        AUTH_LOG(UDA_LOG_DEBUG,
            "Auth: applying legacy claim policy: azp must equal client_id '%s'\n",
            cfg.client_id.c_str());
        const auto it = payload.find("azp");
        if (it == payload.end() || !it->is_string() || it->get_ref<const std::string&>() != cfg.client_id) {
            throw AuthError(AuthErrorCode::ClaimPolicyFailed,
                "Token claim 'azp' does not match configured client_id (legacy policy)", verified_sub(payload));
        }
    }

    if (cfg.has_required_claims()) {
        const ClaimPolicy policy = ClaimPolicy::parse(cfg.required_claims); // validate() has parsed it
        AUTH_LOG(UDA_LOG_DEBUG, "Auth: applying required_claims policy\n");
        std::string policy_error;
        if (!policy.check(payload, policy_error)) {
            throw AuthError(AuthErrorCode::ClaimPolicyFailed,
                "Token claim policy check failed: " + policy_error, verified_sub(payload));
        }
        AUTH_LOG(UDA_LOG_DEBUG, "Auth: required_claims policy passed\n");
    }

    AUTH_LOG(UDA_LOG_DEBUG, "Auth: token validation succeeded\n");
    return payload;
}

// -------------------------------------------------------------------------
// Public authenticate() overloads

PayloadType authenticate(const std::string& token,
                         const OidcConfig& cfg,
                         const HttpFetcher& fetcher)
{
    return authenticate_impl(token, cfg, fetcher, global_jwks_cache());
}

PayloadType authenticate(const std::string& token,
                         const OidcConfig& cfg,
                         const HttpFetcher& fetcher,
                         JwksCache& cache)
{
    return authenticate_impl(token, cfg, fetcher, cache);
}


const OidcConfig& select_provider(const AuthConfig& config, const std::string& token)
{
    if (config.providers.empty()) {
        throw AuthError(AuthErrorCode::ConfigInvalid,
            "No OIDC identity provider is configured (" + config.source + ")");
    }
    if (config.providers.size() == 1) {
        return config.providers.front();
    }

    const auto iss = unverified_issuer(decode_token(token));
    if (!iss) {
        throw AuthError(AuthErrorCode::TokenBadIssuer,
            "Token has no issuer (iss) claim; this server trusts " +
            std::to_string(config.providers.size()) + " identity providers and selects one by issuer");
    }

    for (const auto& provider : config.providers) {
        if (provider.issuer == *iss) {
            AUTH_LOG(UDA_LOG_DEBUG, "Auth: token issuer matches provider '%s'\n", provider.name.c_str());
            return provider;
        }
    }
    throw AuthError(AuthErrorCode::TokenBadIssuer,
        "Token issuer '" + describe_untrusted_issuer(*iss) + "' is not one of this server's trusted identity providers");
}

} // namespace authentication
} // namespace uda
