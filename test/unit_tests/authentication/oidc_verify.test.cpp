// JWT verification tests using injected mock HTTP fetcher.
// RSA key pairs are generated at test startup (no hardcoded keys).
// Tests call authenticate(token, cfg, fetcher) directly — no network, no cURL.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <openssl/bn.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/ssl.h>

#include <nlohmann/json.hpp>
#include <jwt-cpp/traits/nlohmann-json/defaults.h>

#include <authentication/jwt_validation.h>
#include <authentication/oidc_config.h>
#include <authentication/auth_error.h>
#include <authentication/jwks_cache.h>

using namespace uda::authentication;
using json = nlohmann::json;

// ---------------------------------------------------------------------------
// Test RSA key helpers

namespace {

// RAII env var guard
struct EnvGuard {
    std::string name;
    EnvGuard(const char* n, const char* v) : name(n) { setenv(n, v, 1); }
    ~EnvGuard() { unsetenv(name.c_str()); }
};

struct EnvCleaner {
    std::vector<std::string> names;
    EnvCleaner(std::initializer_list<const char*> ns) {
        for (const char* n : ns) { names.emplace_back(n); unsetenv(n); }
    }
    ~EnvCleaner() { for (const auto& n : names) unsetenv(n.c_str()); }
};

struct RsaTestKey {
    std::string private_pem;
    std::string public_pem;
    std::string jwks_json;
    std::string kid = "test-key-1";
};

std::string bio_to_string(BIO* bio)
{
    char* data;
    long len = BIO_get_mem_data(bio, &data);
    return std::string(data, static_cast<size_t>(len));
}

std::string bn_to_base64url(const BIGNUM* bn)
{
    const int nbytes = BN_num_bytes(bn);
    std::vector<unsigned char> buf(static_cast<size_t>(nbytes));
    BN_bn2bin(bn, buf.data());

    BIO* chain = BIO_push(BIO_new(BIO_f_base64()), BIO_new(BIO_s_mem()));
    BIO_set_flags(chain, BIO_FLAGS_BASE64_NO_NL);
    BIO_write(chain, buf.data(), nbytes);
    BIO_flush(chain);
    BUF_MEM* bptr;
    BIO_get_mem_ptr(chain, &bptr);
    std::string result(bptr->data, bptr->length);
    BIO_free_all(chain);

    for (char& c : result) {
        if (c == '+') c = '-';
        else if (c == '/') c = '_';
    }
    while (!result.empty() && result.back() == '=') result.pop_back();
    return result;
}

RsaTestKey generate_rsa_test_key(const std::string& kid = "test-key-1")
{
    EVP_PKEY_CTX* pctx = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
    EVP_PKEY_keygen_init(pctx);
    EVP_PKEY_CTX_set_rsa_keygen_bits(pctx, 2048);
    EVP_PKEY* pkey = nullptr;
    EVP_PKEY_keygen(pctx, &pkey);
    EVP_PKEY_CTX_free(pctx);

    BIO* privbio = BIO_new(BIO_s_mem());
    PEM_write_bio_PrivateKey(privbio, pkey, nullptr, nullptr, 0, nullptr, nullptr);
    std::string private_pem = bio_to_string(privbio);
    BIO_free(privbio);

    BIO* pubbio = BIO_new(BIO_s_mem());
    PEM_write_bio_PUBKEY(pubbio, pkey);
    std::string public_pem = bio_to_string(pubbio);
    BIO_free(pubbio);

    // Extract RSA n and e for JWKS construction
    const BIGNUM* n_bn = nullptr;
    const BIGNUM* e_bn = nullptr;

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    BIGNUM* n_tmp = nullptr;
    BIGNUM* e_tmp = nullptr;
    EVP_PKEY_get_bn_param(pkey, "n", &n_tmp);
    EVP_PKEY_get_bn_param(pkey, "e", &e_tmp);
    n_bn = n_tmp;
    e_bn = e_tmp;
#else
    const RSA* rsa = EVP_PKEY_get0_RSA(pkey);
    RSA_get0_key(rsa, &n_bn, &e_bn, nullptr);
#endif

    const std::string n_b64 = bn_to_base64url(n_bn);
    const std::string e_b64 = bn_to_base64url(e_bn);

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    BN_free(const_cast<BIGNUM*>(n_bn));
    BN_free(const_cast<BIGNUM*>(e_bn));
#endif

    EVP_PKEY_free(pkey);

    json jwks = {
        {"keys", json::array({
            {
                {"kty", "RSA"},
                {"use", "sig"},
                {"alg", "RS256"},
                {"kid", kid},
                {"n", n_b64},
                {"e", e_b64},
            }
        })}
    };

    RsaTestKey k;
    k.private_pem = private_pem;
    k.public_pem  = public_pem;
    k.jwks_json   = jwks.dump();
    k.kid         = kid;
    return k;
}

// Generate one key pair per test binary (expensive but necessary)
const RsaTestKey& test_key()
{
    static const RsaTestKey key = generate_rsa_test_key();
    return key;
}

// Build a signed JWT with sensible defaults; callers can override fields.
struct TokenBuilder {
    std::string issuer    = "https://test-issuer.example.com";
    std::string audience  = "test-audience";
    std::string azp       = "test-client";
    std::string scope     = "openid uda.read";
    std::string kid       = "test-key-1";
    int         exp_secs  = 300; // seconds from now; negative for already-expired
    std::string sign_alg  = "RS256"; // "RS256", "RS384", or "RS512"
    bool        omit_exp  = false;   // true: sign a token with no exp claim
    double      extra_exp = 0;       // when omit_exp and non-zero: set this raw numeric exp
    std::vector<std::pair<std::string, nlohmann::json>> raw_claims; // set last, replacing any claim of that name

    std::string build(const RsaTestKey& k) const
    {
        auto now = std::chrono::system_clock::now();
        auto exp = now + std::chrono::seconds(exp_secs);

        auto creator = jwt::create()
            .set_type("JWT")
            .set_issuer(issuer)
            .set_audience(audience)
            .set_issued_at(now)
            .set_payload_claim("azp",   jwt::claim(azp))
            .set_payload_claim("scope", jwt::claim(scope));

        if (!omit_exp) {
            creator.set_expires_at(exp);
        } else if (extra_exp != 0) {
            creator.set_payload_claim("exp", jwt::claim(nlohmann::json(extra_exp)));
        }

        for (const auto& [name, value] : raw_claims) {
            creator.set_payload_claim(name, jwt::claim(value));
        }

        if (!kid.empty()) {
            creator.set_key_id(kid);
        }

        if (sign_alg == "RS384") {
            return creator.sign(jwt::algorithm::rs384(k.public_pem, k.private_pem, "", ""));
        }
        if (sign_alg == "RS512") {
            return creator.sign(jwt::algorithm::rs512(k.public_pem, k.private_pem, "", ""));
        }
        return creator.sign(jwt::algorithm::rs256(k.public_pem, k.private_pem, "", ""));
    }
};

// Mock fetcher: returns jwks_json for any URL.
HttpFetcher make_jwks_fetcher(const std::string& jwks_json)
{
    return [jwks_json](const std::string& /* url */) { return jwks_json; };
}

// Build a minimal OidcConfig for tests.
OidcConfig make_cfg(const std::string& issuer   = "https://test-issuer.example.com",
                    const std::string& audience  = "test-audience",
                    const std::string& jwks_uri  = "https://test-issuer.example.com/jwks")
{
    OidcConfig cfg;
    cfg.issuer           = issuer;
    cfg.audience         = audience;
    cfg.jwks_uri         = jwks_uri;
    cfg.allowed_algs     = {"RS256"};
    cfg.verify_issuer    = true;
    cfg.verify_audience  = true;
    cfg.clock_skew_seconds = 5;
    return cfg;
}

// Catch2 helper: require an AuthError with a specific code.
template<typename F>
void require_auth_error(F&& fn, AuthErrorCode expected_code)
{
    try {
        fn();
        FAIL("Expected AuthError to be thrown");
    } catch (const AuthError& e) {
        REQUIRE( e.code == expected_code );
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Happy-path: valid token passes all checks

TEST_CASE("authenticate succeeds with valid RS256 token", "[oidc_verify]")
{
    const auto& k = test_key();
    const std::string token = TokenBuilder{}.build(k);
    const OidcConfig cfg    = make_cfg();
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    PayloadType payload;
    REQUIRE_NOTHROW( payload = authenticate(token, cfg, fetch) );
    REQUIRE( payload.count("azp") == 1 );
    REQUIRE( payload.at("azp") == "test-client" ); // string claims stored as raw strings (no JSON quotes)
}

// ---------------------------------------------------------------------------
// Empty / missing token

TEST_CASE("authenticate throws on empty token", "[oidc_verify]")
{
    const OidcConfig cfg    = make_cfg();
    const HttpFetcher fetch = make_jwks_fetcher(test_key().jwks_json);

    require_auth_error([&]{ authenticate("", cfg, fetch); }, AuthErrorCode::TokenMissing);
}

// ---------------------------------------------------------------------------
// Missing OIDC config

TEST_CASE("authenticate throws when no issuer and no jwks_uri configured", "[oidc_verify]")
{
    OidcConfig cfg;
    cfg.audience         = "aud";
    cfg.allowed_algs     = {"RS256"};
    // issuer and jwks_uri both empty
    const HttpFetcher fetch = make_jwks_fetcher(test_key().jwks_json);

    require_auth_error(
        [&]{ authenticate("some-token", cfg, fetch); },
        AuthErrorCode::ConfigInvalid);
}

// ---------------------------------------------------------------------------
// Expired token

TEST_CASE("authenticate rejects expired token", "[oidc_verify]")
{
    const auto& k = test_key();
    TokenBuilder tb;
    tb.exp_secs = -60; // expired a minute ago
    const std::string token = tb.build(k);
    const OidcConfig cfg    = make_cfg(); // clock_skew_seconds=5, not enough to cover 60 s expiry
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    require_auth_error([&]{ authenticate(token, cfg, fetch); }, AuthErrorCode::TokenExpired);
}

// ---------------------------------------------------------------------------
// No exp claim: refused unless the provider opts in

TEST_CASE("authenticate rejects a token with no exp claim by default", "[oidc_verify][exp]")
{
    const auto& k = test_key();
    TokenBuilder tb;
    tb.omit_exp = true;
    const std::string token = tb.build(k);
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    const OidcConfig cfg = make_cfg();
    REQUIRE_FALSE( cfg.allow_no_exp );
    require_auth_error([&]{ authenticate(token, cfg, fetch); }, AuthErrorCode::TokenInvalid);
}

TEST_CASE("authenticate accepts a token with no exp claim when allow_no_exp is set", "[oidc_verify][exp]")
{
    const auto& k = test_key();
    TokenBuilder tb;
    tb.omit_exp = true;
    const std::string token = tb.build(k);
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    OidcConfig cfg = make_cfg();
    cfg.allow_no_exp = true;
    REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
}

TEST_CASE("authenticate rejects a token whose exp is absurdly far in the future", "[oidc_verify][exp]")
{
    // Beyond time_t range. Depending on the platform jwt-cpp's own check rejects it first
    // (as expired, after the conversion overflows) or our usable-exp check does (704); either
    // way it must not be accepted by default.
    const auto& k = test_key();
    TokenBuilder tb;
    tb.omit_exp = true;
    tb.extra_exp = 1e300;
    const std::string token = tb.build(k);
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    const OidcConfig cfg = make_cfg();
    REQUIRE_THROWS_AS( authenticate(token, cfg, fetch), AuthError );
}

TEST_CASE("a date claim too large to convert is refused, not overflowed", "[oidc_verify][exp]")
{
    // jwt-cpp scales exp/nbf/iat to clock ticks in 64-bit integers; these used to overflow (UB, found by UBSan).
    const auto& k = test_key();
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
    OidcConfig cfg = make_cfg();

    const std::string name = GENERATE(as<std::string>{}, "exp", "nbf", "iat");
    const nlohmann::json value = GENERATE(
        nlohmann::json(INT64_MAX), nlohmann::json(INT64_MIN), nlohmann::json(1e300), nlohmann::json(-1e300),
        nlohmann::json(UINT64_MAX), nlohmann::json(-9223372036854775807LL / 2));
    CAPTURE(name, value.dump());

    TokenBuilder tb;
    tb.raw_claims.emplace_back(name, value);
    const std::string token = tb.build(k);
    try {
        authenticate(token, cfg, fetch);
        FAIL("token accepted");
    } catch (const AuthError& e) {
        REQUIRE( e.code == AuthErrorCode::TokenInvalid );
    }

    cfg.allow_no_exp = true; // must not make the range check optional
    try {
        authenticate(token, cfg, fetch);
        FAIL("token accepted with allow_no_exp");
    } catch (const AuthError& e) {
        REQUIRE( e.code == AuthErrorCode::TokenInvalid );
    }
}

TEST_CASE("early and zero nbf and iat are accepted on an otherwise valid token", "[oidc_verify][exp]")
{
    const auto& k = test_key();
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
    const OidcConfig cfg = make_cfg();

    TokenBuilder tb;
    tb.exp_secs = 3600;
    tb.raw_claims.emplace_back("nbf", -1);
    tb.raw_claims.emplace_back("iat", 0);
    REQUIRE_NOTHROW( authenticate(tb.build(k), cfg, fetch) );
}

TEST_CASE("the date range bound is 9e9 seconds, inclusive", "[oidc_verify][exp]")
{
    const auto& k = test_key();
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
    const OidcConfig cfg = make_cfg();
    const std::string name = GENERATE(as<std::string>{}, "exp", "nbf", "iat");
    CAPTURE(name);

    const auto outcome = [&](double value) -> std::pair<bool, std::string> {
        TokenBuilder tb;
        tb.raw_claims.emplace_back(name, nlohmann::json(value));
        try {
            authenticate(tb.build(k), cfg, fetch);
            return {true, ""};
        } catch (const AuthError& e) {
            return {false, e.what()};
        }
    };
    const auto range_refusal = [](const std::string& what) {
        return what.find("outside the range") != std::string::npos;
    };

    SECTION("just past the bound is refused by the range check, in both directions") {
        for (const double v : {9.0e9 + 1, -9.0e9 - 1}) {
            CAPTURE(v);
            const auto [ok, what] = outcome(v);
            REQUIRE_FALSE( ok );
            REQUIRE( range_refusal(what) );
        }
    }
    SECTION("exactly at and just inside the bound passes the range check") {
        for (const double v : {9.0e9, 9.0e9 - 1, -9.0e9, -9.0e9 + 1}) {
            CAPTURE(v);
            const auto [ok, what] = outcome(v);
            // May still fail for other reasons (nbf/iat in the future, exp in the past), never as out of range.
            REQUIRE_FALSE( range_refusal(what) );
        }
    }
}

TEST_CASE("a token with exp is accepted whatever allow_no_exp says", "[oidc_verify][exp]")
{
    const auto& k = test_key();
    const std::string token = TokenBuilder{}.build(k);
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    OidcConfig cfg = make_cfg();
    REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
    cfg.allow_no_exp = true;
    REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
}

// ---------------------------------------------------------------------------
// Issuer mismatch

TEST_CASE("authenticate rejects token with wrong issuer", "[oidc_verify]")
{
    const auto& k = test_key();
    TokenBuilder tb;
    tb.issuer = "https://evil.example.com";
    const std::string token = tb.build(k);
    // make_cfg() sets verify_issuer=true and issuer="https://test-issuer.example.com"
    const OidcConfig cfg    = make_cfg();
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    require_auth_error([&]{ authenticate(token, cfg, fetch); }, AuthErrorCode::TokenBadIssuer);
}

// ---------------------------------------------------------------------------
// Audience mismatch

TEST_CASE("authenticate rejects token with wrong audience", "[oidc_verify]")
{
    const auto& k = test_key();
    TokenBuilder tb;
    tb.audience = "wrong-audience";
    const std::string token = tb.build(k);
    // make_cfg() sets verify_audience=true and audience="test-audience"
    const OidcConfig cfg    = make_cfg();
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    require_auth_error([&]{ authenticate(token, cfg, fetch); }, AuthErrorCode::TokenBadAudience);
}

// ---------------------------------------------------------------------------
// Legacy Keycloak azp check

TEST_CASE("authenticate applies legacy azp check when using Keycloak config", "[oidc_verify]")
{
    const auto& k = test_key();

    SECTION("matching azp succeeds") {
        TokenBuilder tb;
        tb.azp = "uda-client";
        const std::string token = tb.build(k);

        OidcConfig cfg;
        cfg.issuer                = tb.issuer;
        cfg.audience              = tb.audience;
        cfg.client_id             = "uda-client";
        cfg.allowed_algs          = {"RS256"};
        cfg.verify_issuer         = true;
        cfg.verify_audience       = true;
        cfg.clock_skew_seconds    = 5;
        cfg.jwks_uri              = "https://test.example/jwks";
        cfg.legacy_keycloak_config = true;

        const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
        REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
    }

    SECTION("mismatched azp fails") {
        TokenBuilder tb;
        tb.azp = "other-client";
        const std::string token = tb.build(k);

        OidcConfig cfg;
        cfg.issuer                = tb.issuer;
        cfg.audience              = tb.audience;
        cfg.client_id             = "uda-client"; // doesn't match
        cfg.allowed_algs          = {"RS256"};
        cfg.verify_issuer         = true;
        cfg.verify_audience       = true;
        cfg.clock_skew_seconds    = 5;
        cfg.jwks_uri              = "https://test.example/jwks";
        cfg.legacy_keycloak_config = true;

        const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
        require_auth_error(
            [&]{ authenticate(token, cfg, fetch); },
            AuthErrorCode::ClaimPolicyFailed);
    }
}

TEST_CASE("a required_claims value with no rules neither disables the azp check nor counts as a policy",
          "[oidc_verify][claim_policy]")
{
    const auto& k = test_key();
    const std::string value = GENERATE(as<std::string>{}, ";", " ", " ; ");
    CAPTURE(value);

    auto legacy_cfg = [&] {
        TokenBuilder tb;
        OidcConfig cfg;
        cfg.issuer                 = tb.issuer;
        cfg.client_id              = "uda-client";
        cfg.allowed_algs           = {"RS256"};
        cfg.verify_issuer          = true;
        cfg.verify_audience        = false;
        cfg.clock_skew_seconds     = 5;
        cfg.jwks_uri               = "https://test.example/jwks";
        cfg.legacy_keycloak_config = true;
        cfg.required_claims        = value;
        return cfg;
    };

    SECTION("legacy azp check still applies: a wrong azp is refused") {
        TokenBuilder tb;
        tb.azp = "other-client";
        const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
        require_auth_error([&]{ authenticate(tb.build(k), legacy_cfg(), fetch); },
                           AuthErrorCode::ClaimPolicyFailed);
    }
    SECTION("legacy azp check still applies: the right azp is accepted") {
        TokenBuilder tb;
        tb.azp = "uda-client";
        const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
        REQUIRE_NOTHROW( authenticate(tb.build(k), legacy_cfg(), fetch) );
    }
    SECTION("alone it is not a claim policy") {
        TokenBuilder tb;
        OidcConfig cfg = legacy_cfg();
        cfg.legacy_keycloak_config = false;
        cfg.client_id.clear();
        CHECK_FALSE( cfg.has_claim_policy() );
        const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
        require_auth_error([&]{ authenticate(tb.build(k), cfg, fetch); }, AuthErrorCode::ConfigInvalid);
    }
    SECTION("a real rule still counts") {
        OidcConfig cfg = legacy_cfg();
        cfg.legacy_keycloak_config = false;
        cfg.client_id.clear();
        cfg.required_claims = value + "; scope:exists";
        CHECK( cfg.has_claim_policy() );
    }
}

// ---------------------------------------------------------------------------
// required_claims policy

TEST_CASE("authenticate applies UDA_SERVER_OIDC_REQUIRED_CLAIMS policy", "[oidc_verify]")
{
    const auto& k = test_key();

    SECTION("scope word present — passes") {
        TokenBuilder tb;
        tb.scope = "openid uda.read";
        const std::string token = tb.build(k);
        OidcConfig cfg           = make_cfg();
        cfg.required_claims      = "scope:contains_word:uda.read";
        const HttpFetcher fetch  = make_jwks_fetcher(k.jwks_json);
        REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
    }

    SECTION("scope word absent — fails") {
        TokenBuilder tb;
        tb.scope = "openid";
        const std::string token = tb.build(k);
        OidcConfig cfg           = make_cfg();
        cfg.required_claims      = "scope:contains_word:uda.read";
        const HttpFetcher fetch  = make_jwks_fetcher(k.jwks_json);
        require_auth_error(
            [&]{ authenticate(token, cfg, fetch); },
            AuthErrorCode::ClaimPolicyFailed);
    }
}

// ---------------------------------------------------------------------------
// Malformed OIDC required_claims spec

TEST_CASE("authenticate throws on malformed UDA_SERVER_OIDC_REQUIRED_CLAIMS", "[oidc_verify]")
{
    const auto& k = test_key();
    const std::string token = TokenBuilder{}.build(k);
    OidcConfig cfg           = make_cfg();
    cfg.required_claims      = "bad_rule_no_op";
    const HttpFetcher fetch  = make_jwks_fetcher(k.jwks_json);

    require_auth_error(
        [&]{ authenticate(token, cfg, fetch); },
        AuthErrorCode::ConfigInvalid);
}

// ---------------------------------------------------------------------------
// No claim policy — must fail unless UDA_SERVER_OIDC_POLICY=none

TEST_CASE("authenticate requires claim policy or explicit opt-out", "[oidc_verify]")
{
    const auto& k = test_key();
    const std::string token = TokenBuilder{}.build(k);
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    EnvCleaner clean{"UDA_SERVER_OIDC_POLICY"};

    SECTION("no audience, no required_claims, no client_id — fails") {
        OidcConfig cfg;
        cfg.issuer          = "https://test-issuer.example.com";
        cfg.jwks_uri        = "https://test.example/jwks";
        cfg.allowed_algs    = {"RS256"};
        cfg.verify_issuer   = true;
        cfg.verify_audience = false;
        cfg.clock_skew_seconds = 5;
        // no audience, no required_claims, no legacy client_id
        require_auth_error(
            [&]{ authenticate(token, cfg, fetch); },
            AuthErrorCode::ConfigInvalid);
    }

    SECTION("policy none bypasses the check") {
        OidcConfig cfg;
        cfg.policy_none     = true;
        cfg.issuer          = "https://test-issuer.example.com";
        cfg.jwks_uri        = "https://test.example/jwks";
        cfg.allowed_algs    = {"RS256"};
        cfg.verify_issuer   = true;
        cfg.verify_audience = false;
        cfg.clock_skew_seconds = 5;
        // With policy none, the check is bypassed — token passes (assuming valid sig/exp/iss)
        REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
    }

    SECTION("UDA_SERVER_OIDC_POLICY=none sets policy none for the environment provider") {
        EnvGuard policy("UDA_SERVER_OIDC_POLICY", "none");
        REQUIRE( OidcConfig::from_env().policy_none );
    }

    SECTION("the environment variable does not apply to a config built any other way") {
        // A provider from the TOML file says its own policy; the variable is not a
        // process-wide override that could quietly relax it.
        EnvGuard policy("UDA_SERVER_OIDC_POLICY", "none");
        OidcConfig cfg;
        cfg.issuer          = "https://test-issuer.example.com";
        cfg.jwks_uri        = "https://test.example/jwks";
        cfg.verify_audience = false;
        require_auth_error(
            [&]{ authenticate(token, cfg, fetch); },
            AuthErrorCode::ConfigInvalid);
    }
}

// ---------------------------------------------------------------------------
// Unsupported algorithm

TEST_CASE("authenticate rejects a token signed with an unsupported algorithm", "[oidc_verify]")
{
    // The token carries the SAME kid as the JWKS key, so it gets past key selection and
    // the algorithm whitelist is what has to reject it. (A token with no kid is rejected
    // earlier, for a different reason — see the no-kid case below.)
    const auto& k = test_key();
    const std::string token = jwt::create()
        .set_type("JWT")
        .set_key_id(k.kid)
        .set_issuer("https://test-issuer.example.com")
        .set_audience("test-audience")
        .set_expires_at(std::chrono::system_clock::now() + std::chrono::minutes{5})
        .set_payload_claim("azp", jwt::claim(std::string("test-client")))
        .sign(jwt::algorithm::hs256{"test-secret-key-long-enough-for-hmac"});

    OidcConfig cfg          = make_cfg();
    cfg.required_claims     = "";
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    require_auth_error([&]{ authenticate(token, cfg, fetch); }, AuthErrorCode::TokenInvalid);
}

TEST_CASE("authenticate rejects algorithm confusion: HS256 signed with the RSA public key",
          "[oidc_verify][attack]")
{
    // The classic JWT attack. The RSA public key is, by definition, public. If the
    // verifier trusted the token's own `alg` header it would HMAC-verify using that
    // public key as the shared secret — which the attacker also has — and accept a token
    // it never signed. The whitelist must pin the algorithm to what the key is for.
    const auto& k = test_key();
    const std::string forged = jwt::create()
        .set_type("JWT")
        .set_key_id(k.kid)
        .set_issuer("https://test-issuer.example.com")
        .set_audience("test-audience")
        .set_expires_at(std::chrono::system_clock::now() + std::chrono::minutes{5})
        .set_payload_claim("azp", jwt::claim(std::string("test-client")))
        .set_payload_claim("sub", jwt::claim(std::string("attacker")))
        .sign(jwt::algorithm::hs256{k.public_pem}); // the public key as the HMAC secret

    OidcConfig cfg          = make_cfg();
    cfg.required_claims     = "";
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    require_auth_error([&]{ authenticate(forged, cfg, fetch); }, AuthErrorCode::TokenInvalid);
}

TEST_CASE("authenticate rejects an unsigned token (alg: none)", "[oidc_verify][attack]")
{
    // The other attack that matters: strip the signature and set alg to none. An
    // unsigned token must never be accepted, whatever its claims say.
    const auto& k = test_key();
    const std::string unsigned_token = jwt::create()
        .set_type("JWT")
        .set_key_id(k.kid)
        .set_issuer("https://test-issuer.example.com")
        .set_audience("test-audience")
        .set_expires_at(std::chrono::system_clock::now() + std::chrono::minutes{5})
        .set_payload_claim("azp", jwt::claim(std::string("test-client")))
        .set_payload_claim("sub", jwt::claim(std::string("attacker")))
        .sign(jwt::algorithm::none{});

    OidcConfig cfg          = make_cfg();
    cfg.required_claims     = "";
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    require_auth_error([&]{ authenticate(unsigned_token, cfg, fetch); },
                       AuthErrorCode::TokenInvalid);
}

TEST_CASE("authenticate rejects a token whose signature was replaced", "[oidc_verify][attack]")
{
    // A validly-structured token whose signature segment has been tampered with.
    const auto& k = test_key();
    std::string token = TokenBuilder{}.build(k);

    const auto last_dot = token.rfind('.');
    REQUIRE(last_dot != std::string::npos);
    // Flip a character in the signature, keeping it base64url-legal.
    token[last_dot + 1] = (token[last_dot + 1] == 'A') ? 'B' : 'A';

    OidcConfig cfg          = make_cfg();
    cfg.required_claims     = "";
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    require_auth_error([&]{ authenticate(token, cfg, fetch); }, AuthErrorCode::TokenInvalid);
}

TEST_CASE("authenticate rejects a token with no kid", "[oidc_verify]")
{
    // Distinct from the algorithm cases above. A kid-less token may only use a JWKS's sole
    // key; here it does, but it is HS256-signed, which the allow-list rejects.
    const std::string token = jwt::create()
        .set_type("JWT")
        .set_issuer("https://test-issuer.example.com")
        .set_audience("test-audience")
        .set_expires_at(std::chrono::system_clock::now() + std::chrono::minutes{5})
        .set_payload_claim("azp", jwt::claim(std::string("test-client")))
        .sign(jwt::algorithm::hs256{"test-secret-key-long-enough-for-hmac"});

    OidcConfig cfg          = make_cfg();
    cfg.required_claims     = "";
    const HttpFetcher fetch = make_jwks_fetcher(test_key().jwks_json);

    require_auth_error([&]{ authenticate(token, cfg, fetch); }, AuthErrorCode::TokenInvalid);
}

TEST_CASE("authenticate rejects a structurally malformed token", "[oidc_verify]")
{
    // Not a JWT at all. This must be a classified token failure (704), not an
    // unclassified internal error.
    OidcConfig cfg          = make_cfg();
    cfg.required_claims     = "";
    const HttpFetcher fetch = make_jwks_fetcher(test_key().jwks_json);

    for (const char* bad : {"not.a.jwt", "aaaa", "...", "a.b", "a.b.c.d"}) {
        require_auth_error([&]{ authenticate(bad, cfg, fetch); }, AuthErrorCode::TokenInvalid);
    }
}

// ---------------------------------------------------------------------------
// OIDC discovery path: mock fetcher returns discovery doc then JWKS

TEST_CASE("authenticate follows OIDC discovery when jwks_uri not set directly", "[oidc_verify]")
{
    const auto& k = test_key();
    const std::string token = TokenBuilder{}.build(k);

    OidcConfig cfg;
    cfg.issuer          = "https://test-issuer.example.com";
    cfg.audience        = "test-audience";
    cfg.allowed_algs    = {"RS256"};
    cfg.verify_issuer   = true;
    cfg.verify_audience = true;
    cfg.clock_skew_seconds = 5;
    // jwks_uri NOT set — should discover via issuer/.well-known/openid-configuration

    const std::string discovery_url = cfg.issuer + "/.well-known/openid-configuration";
    const std::string jwks_url      = cfg.issuer + "/jwks";
    const json discovery_doc = {
        {"issuer",   cfg.issuer},
        {"jwks_uri", jwks_url},
    };

    HttpFetcher fetch = [&](const std::string& url) -> std::string {
        if (url == discovery_url) return discovery_doc.dump();
        if (url == jwks_url)      return k.jwks_json;
        throw std::runtime_error("Unexpected URL in test: " + url);
    };

    REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
}

TEST_CASE("authenticate rejects discovery when issuer in doc mismatches config", "[oidc_verify]")
{
    const auto& k = test_key();

    OidcConfig cfg;
    // Use a unique issuer URL so this test's discovery URL is not already in the
    // process-global discovery cache from the "follows OIDC discovery" test above.
    cfg.issuer          = "https://bad-discovery.example.com";
    // The token names the configured issuer, so it is the discovery document, not the
    // token, that disagrees.
    TokenBuilder builder;
    builder.issuer = cfg.issuer;
    const std::string token = builder.build(k);
    cfg.audience        = "test-audience";
    cfg.allowed_algs    = {"RS256"};
    cfg.verify_issuer   = true;
    cfg.verify_audience = true;
    cfg.clock_skew_seconds = 5;

    // Discovery doc returns an issuer that doesn't match cfg.issuer
    const json discovery_doc = {
        {"issuer",   "https://evil.example.com"},
        {"jwks_uri", cfg.issuer + "/jwks"},
    };

    HttpFetcher fetch = [&](const std::string& url) -> std::string {
        if (url.find("openid-configuration") != std::string::npos) return discovery_doc.dump();
        return k.jwks_json;
    };

    require_auth_error(
        [&]{ authenticate(token, cfg, fetch); },
        AuthErrorCode::ConfigInvalid);
}

// ---------------------------------------------------------------------------
// Array-claim regression
//
// An array-typed claim must reach PayloadType as its JSON serialisation. An earlier
// implementation stored the literal string "array" instead, because picojson's
// value::to_str() reports the type name rather than the contents for non-scalars.
// Kept as a regression test: the payload map is built from the decoded payload JSON,
// so any claim type must round-trip as JSON text.

TEST_CASE("authenticate exposes array claim as JSON string, not literal 'array'", "[oidc_verify]")
{
    const auto& k = test_key();

    // Build a token with an array payload claim "roles"
    const json roles_arr = json::array({"admin", "user"});

    auto now = std::chrono::system_clock::now();
    const std::string token = jwt::create()
        .set_type("JWT")
        .set_issuer("https://test-issuer.example.com")
        .set_audience("test-audience")
        .set_issued_at(now)
        .set_expires_at(now + std::chrono::minutes{5})
        .set_key_id("test-key-1")
        .set_payload_claim("azp",   jwt::claim(std::string("test-client")))
        .set_payload_claim("roles", jwt::claim(roles_arr))
        .sign(jwt::algorithm::rs256(k.public_pem, k.private_pem, "", ""));

    const OidcConfig cfg    = make_cfg();
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    PayloadType payload;
    REQUIRE_NOTHROW( payload = authenticate(token, cfg, fetch) );

    REQUIRE( payload.count("roles") == 1 );
    const auto& roles_json = payload.at("roles");
    REQUIRE( roles_json.is_array() );
    REQUIRE( roles_json.size() == 2 );
}

// ---------------------------------------------------------------------------
// RS384 and RS512 algorithm support

TEST_CASE("authenticate accepts RS384 token when configured for RS384", "[oidc_verify]")
{
    const auto& k = test_key();
    TokenBuilder tb;
    tb.sign_alg = "RS384";
    const std::string token = tb.build(k);

    OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience",
                              "https://rs384-test.example.com/jwks");
    cfg.allowed_algs = {"RS384"};
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
}

TEST_CASE("authenticate accepts RS512 token when configured for RS512", "[oidc_verify]")
{
    const auto& k = test_key();
    TokenBuilder tb;
    tb.sign_alg = "RS512";
    const std::string token = tb.build(k);

    OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience",
                              "https://rs512-test.example.com/jwks");
    cfg.allowed_algs = {"RS512"};
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    REQUIRE_NOTHROW( authenticate(token, cfg, fetch) );
}

TEST_CASE("authenticate rejects RS256 token when only RS512 is allowed", "[oidc_verify]")
{
    const auto& k = test_key();
    const std::string token = TokenBuilder{}.build(k); // signed with RS256

    OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience",
                              "https://rs512-reject.example.com/jwks");
    cfg.allowed_algs = {"RS512"};
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);

    require_auth_error(
        [&]{ authenticate(token, cfg, fetch); },
        AuthErrorCode::TokenInvalid);
}

// ---------------------------------------------------------------------------
// JWKS cache behaviour

TEST_CASE("JWKS cache: second call with same URI uses cached JWKS", "[oidc_verify][jwks_cache]")
{
    const auto& k = test_key();
    // Use a unique URI so this test doesn't collide with other tests' cache entries.
    const OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience",
                                    "https://cache-hit-unique-1.example.com/jwks");

    int fetch_count = 0;
    const HttpFetcher counting_fetch = [&](const std::string&) -> std::string {
        ++fetch_count;
        return k.jwks_json;
    };

    const std::string token1 = TokenBuilder{}.build(k);
    const std::string token2 = TokenBuilder{}.build(k);

    REQUIRE_NOTHROW( authenticate(token1, cfg, counting_fetch) );
    REQUIRE_NOTHROW( authenticate(token2, cfg, counting_fetch) );
    REQUIRE( fetch_count == 1 ); // second call reused the cached JWKS
}

TEST_CASE("JWKS cache: kid-not-found in a cached key set triggers one force-refresh retry", "[oidc_verify][jwks_cache]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience",
                                    "https://kid-retry-unique-1.example.com/jwks");

    // The cached key set is stale: same key material, but the kid the token carries is absent. The issuer has since
    // rotated its keys, so a refresh finds the right one.
    json stale_jwks = json::parse(k.jwks_json);
    stale_jwks["keys"][0]["kid"] = "stale-wrong-kid";
    const std::string stale_str = stale_jwks.dump();

    int fetch_count = 0;
    const HttpFetcher rotating_fetch = [&](const std::string&) -> std::string {
        ++fetch_count;
        return fetch_count == 1 ? stale_str : k.jwks_json;
    };

    JwksCache cache(300);
    TokenBuilder stale_token;
    stale_token.kid = "stale-wrong-kid";
    // Prime the cache with the stale set (this token's kid is in it)
    REQUIRE_NOTHROW( authenticate(stale_token.build(k), cfg, rotating_fetch, cache) );
    REQUIRE( fetch_count == 1 );

    // The token with the rotated key's kid: the cached set lacks it -> one refresh -> found
    REQUIRE_NOTHROW( authenticate(TokenBuilder{}.build(k), cfg, rotating_fetch, cache) );
    REQUIRE( fetch_count == 2 ); // the cached fetch plus one refresh
}

// ---------------------------------------------------------------------------
// What an unauthenticated connection can make the server fetch (RC4, D5)

namespace {

struct FetchLog {
    std::vector<std::string> urls;
    HttpFetcher fetcher(const std::string& jwks)
    {
        return [this, jwks](const std::string& url) -> std::string {
            urls.push_back(url);
            if (url.find("/.well-known/openid-configuration") != std::string::npos) {
                return json({{"issuer", "https://test-issuer.example.com"},
                             {"jwks_uri", "https://test-issuer.example.com/jwks"}}).dump();
            }
            return jwks;
        };
    }
};

} // namespace

TEST_CASE("a token that is not a JWT makes no fetch at all", "[oidc_verify][fetch_limits]")
{
    OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience", ""); // discovery would be needed
    cfg.verify_issuer = false;
    FetchLog log;
    JwksCache cache(300);

    require_auth_error([&]{ authenticate("this.is.junk", cfg, log.fetcher(test_key().jwks_json), cache); },
                       AuthErrorCode::TokenInvalid);
    CHECK( log.urls.empty() );
}

TEST_CASE("a token with an unsupported algorithm makes no fetch", "[oidc_verify][fetch_limits]")
{
    OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience", "");
    cfg.verify_issuer = false;
    FetchLog log;
    JwksCache cache(300);

    const std::string token = jwt::create().set_type("JWT").set_issuer("x").set_key_id("k")
                                  .sign(jwt::algorithm::hs256{"a shared secret"});
    require_auth_error([&]{ authenticate(token, cfg, log.fetcher(test_key().jwks_json), cache); },
                       AuthErrorCode::TokenInvalid);
    CHECK( log.urls.empty() );
}

TEST_CASE("a token whose key id is not a string makes no fetch", "[oidc_verify][fetch_limits]")
{
    const auto& k = test_key();
    OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience", "");
    cfg.verify_issuer = false;
    FetchLog log;
    JwksCache cache(300);

    const std::string token = jwt::create().set_type("JWT").set_issuer("x")
                                  .set_header_claim("kid", jwt::claim(json(7)))
                                  .sign(jwt::algorithm::rs256(k.public_pem, k.private_pem, "", ""));
    require_auth_error([&]{ authenticate(token, cfg, log.fetcher(k.jwks_json), cache); }, AuthErrorCode::TokenInvalid);
    CHECK( log.urls.empty() );
}

TEST_CASE("an unknown key id with nothing cached costs the discovery fetch and one key fetch", "[oidc_verify][fetch_limits]")
{
    const auto& k = test_key();
    OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience", "");
    FetchLog log;
    JwksCache cache(300);

    TokenBuilder tb;
    tb.kid = "no-such-kid";
    require_auth_error([&]{ authenticate(tb.build(k), cfg, log.fetcher(k.jwks_json), cache); }, AuthErrorCode::TokenInvalid);
    CHECK( log.urls.size() == 2 ); // discovery + keys: the key set was just fetched, so a refresh cannot help
}

TEST_CASE("an unknown key id against a cached key set refreshes once, never more", "[oidc_verify][fetch_limits]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg();
    FetchLog log;
    JwksCache cache(300);

    REQUIRE_NOTHROW( authenticate(TokenBuilder{}.build(k), cfg, log.fetcher(k.jwks_json), cache) );
    REQUIRE( log.urls.size() == 1 );

    TokenBuilder tb;
    tb.kid = "no-such-kid";
    require_auth_error([&]{ authenticate(tb.build(k), cfg, log.fetcher(k.jwks_json), cache); }, AuthErrorCode::TokenInvalid);
    CHECK( log.urls.size() == 2 ); // the cached set lacked the kid: one refresh
}

TEST_CASE("a configured jwks_uri skips discovery", "[oidc_verify][fetch_limits]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg(); // jwks_uri set
    FetchLog log;
    JwksCache cache(300);

    REQUIRE_NOTHROW( authenticate(TokenBuilder{}.build(k), cfg, log.fetcher(k.jwks_json), cache) );
    REQUIRE( log.urls.size() == 1 );
    CHECK( log.urls[0] == cfg.jwks_uri );
}

TEST_CASE("a token with no key id never triggers a refresh", "[oidc_verify][fetch_limits]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg();
    FetchLog log;
    JwksCache cache(300);

    json two = json::parse(k.jwks_json);
    two["keys"].push_back(two["keys"][0]);
    two["keys"][1]["kid"] = "other";

    TokenBuilder tb;
    tb.kid = ""; // no kid, and the set has two keys: no key can be selected
    require_auth_error([&]{ authenticate(tb.build(k), cfg, log.fetcher(two.dump()), cache); }, AuthErrorCode::TokenInvalid);
    CHECK( log.urls.size() == 1 );
}

TEST_CASE("outbound identity-provider requests time out in seconds, not tens of seconds", "[oidc_verify][fetch_limits]")
{
    const HttpOptions defaults;
    CHECK( defaults.connect_timeout_ms == 2000 );
    CHECK( defaults.total_timeout_ms == 5000 );
}

// ---------------------------------------------------------------------------
// OidcConfig::from_env() round-trip integration test

TEST_CASE("authenticate succeeds when OidcConfig is loaded from environment", "[oidc_verify][integration]")
{
    const auto& k = test_key();

    // Use unique values to avoid JWKS/discovery cache interference with other tests.
    const std::string issuer   = "https://from-env-unique-1.example.com";
    const std::string jwks_uri = "https://from-env-unique-1.example.com/jwks";

    EnvGuard g_issuer("UDA_SERVER_OIDC_ISSUER",       issuer.c_str());
    EnvGuard g_jwks  ("UDA_SERVER_OIDC_JWKS_URI",      jwks_uri.c_str());
    EnvGuard g_algs  ("UDA_SERVER_OIDC_ALLOWED_ALGS",  "RS256");
    // Ensure no audience or claim-policy env vars leak in from the environment.
    EnvCleaner cleanup({"UDA_SERVER_OIDC_REQUIRED_CLAIMS",
                        "UDA_SERVER_OIDC_CLIENT_ID", "UDA_SERVER_KEYCLOAK_REALM",
                        "UDA_SERVER_KEYCLOAK_CLIENT_ID"});
    EnvGuard g_audience("UDA_SERVER_OIDC_AUDIENCE", "test-audience");

    TokenBuilder tb;
    tb.issuer = issuer;
    const std::string token = tb.build(k);

    const OidcConfig cfg = OidcConfig::from_env();
    REQUIRE( cfg.issuer   == issuer );
    REQUIRE( cfg.jwks_uri == jwks_uri );
    REQUIRE( cfg.audience == "test-audience" );
    REQUIRE( cfg.verify_audience == true );

    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
    PayloadType payload;
    REQUIRE_NOTHROW( payload = authenticate(token, cfg, fetch) );
    REQUIRE( payload.count("azp") == 1 );
    REQUIRE( payload.at("azp") == "test-client" );
}

// ---------------------------------------------------------------------------
// JwksCache injection — test isolation via explicit cache

TEST_CASE("authenticate with explicit cache: second call reuses cached JWKS", "[oidc_verify]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience",
                                    "https://explicit-cache-test-1.example.com/jwks");
    const std::string token = TokenBuilder{}.build(k);

    int fetch_count = 0;
    const HttpFetcher counting_fetch = [&](const std::string&) -> std::string {
        ++fetch_count;
        return k.jwks_json;
    };

    JwksCache fresh_cache(300);
    REQUIRE_NOTHROW( authenticate(token, cfg, counting_fetch, fresh_cache) );
    REQUIRE_NOTHROW( authenticate(token, cfg, counting_fetch, fresh_cache) );
    REQUIRE( fetch_count == 1 ); // second call hits the injected cache
}

TEST_CASE("authenticate with explicit cache: fresh cache does not share entries with global", "[oidc_verify]")
{
    const auto& k = test_key();
    // Use a URI that's definitely been fetched by other tests (via global cache)
    const OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience",
                                    "https://test-issuer.example.com/jwks");
    const std::string token = TokenBuilder{}.build(k);

    int fetch_count = 0;
    const HttpFetcher counting_fetch = [&](const std::string&) -> std::string {
        ++fetch_count;
        return k.jwks_json;
    };

    // Fresh cache starts empty — must fetch even if global cache has this URI
    JwksCache fresh_cache(300);
    REQUIRE_NOTHROW( authenticate(token, cfg, counting_fetch, fresh_cache) );
    REQUIRE( fetch_count == 1 );
}

TEST_CASE("authenticate accepts a kid-less token when the JWKS has exactly one key", "[oidc_verify]")
{
    // Some providers omit kid when they publish a single signing key.
    const auto& k = test_key();
    TokenBuilder b;
    b.kid = "";
    const std::string token = b.build(k);
    const HttpFetcher fetch = make_jwks_fetcher(k.jwks_json);
    JwksCache cache(300);   // own cache: the global one holds earlier tests' key sets
    REQUIRE_NOTHROW( authenticate(token, make_cfg(), fetch, cache) );
}

TEST_CASE("authenticate rejects a kid-less token when the JWKS has several keys", "[oidc_verify]")
{
    const auto& k = test_key();
    TokenBuilder b;
    b.kid = "";
    const std::string token = b.build(k);

    auto both = nlohmann::json::parse(k.jwks_json);
    const auto other = nlohmann::json::parse(generate_rsa_test_key("other-key").jwks_json);
    for (const auto& key : other["keys"]) {
        both["keys"].push_back(key);
    }
    REQUIRE( both["keys"].size() == 2 );
    const HttpFetcher fetch = make_jwks_fetcher(both.dump());
    JwksCache cache(300);
    require_auth_error([&]{ authenticate(token, make_cfg(), fetch, cache); }, AuthErrorCode::TokenInvalid);
}

TEST_CASE("a JWKS response that is not a key set is a JWKS failure, not a token fault", "[oidc_verify]")
{
    // A proxy error page served with HTTP 200, say. Blaming the client's token (704)
    // would send the operator looking in the wrong place.
    const std::string token = TokenBuilder{}.build(test_key());
    const HttpFetcher fetch = make_jwks_fetcher("<html>Service Unavailable</html>");
    JwksCache cache(300);
    require_auth_error([&]{ authenticate(token, make_cfg(), fetch, cache); }, AuthErrorCode::JwksFetchFailed);
    // And it was not cached: a later good response is used straight away.
    REQUIRE_NOTHROW( authenticate(token, make_cfg(), make_jwks_fetcher(test_key().jwks_json), cache) );
}

// ---------------------------------------------------------------------------
// Malformed input from the IdP or the token must stay inside the AuthError family.
// A nlohmann type_error or a std::bad_cast escaping would reach the client as a generic
// 999 and be audited as a bad signature.

namespace {

OidcConfig discovery_cfg(const std::string& issuer)
{
    OidcConfig cfg = make_cfg(issuer);
    cfg.jwks_uri = ""; // force discovery
    return cfg;
}

HttpFetcher discovery_fetcher(const std::string& discovery_body, const std::string& jwks)
{
    return [discovery_body, jwks](const std::string& url) -> std::string {
        if (url.find("openid-configuration") != std::string::npos) return discovery_body;
        return jwks;
    };
}

} // namespace

TEST_CASE("a malformed discovery document is a discovery failure", "[oidc_verify]")
{
    const auto& k = test_key();
    const std::string issuer = "https://malformed-discovery.example.com";
    TokenBuilder b;
    b.issuer = issuer;
    const std::string token = b.build(k);

    for (const std::string body : {
             std::string(R"(["not", "an", "object"])"),
             std::string(R"({"issuer": 42, "jwks_uri": "https://x.example.com/jwks"})"),
             json{{"issuer", issuer}, {"jwks_uri", 42}}.dump(),
             json{{"issuer", issuer}}.dump(),
         }) {
        JwksCache cache(300);
        require_auth_error([&]{ authenticate(token, discovery_cfg(issuer), discovery_fetcher(body, k.jwks_json), cache); },
                           AuthErrorCode::DiscoveryFailed);
    }
}

TEST_CASE("a token whose kid is not a string is an invalid token", "[oidc_verify]")
{
    const auto& k = test_key();
    const std::string token = jwt::create()
        .set_type("JWT")
        .set_header_claim("kid", jwt::claim(json(42)))
        .set_issuer("https://test-issuer.example.com")
        .set_audience("test-audience")
        .set_expires_at(std::chrono::system_clock::now() + std::chrono::minutes{5})
        .sign(jwt::algorithm::rs256(k.public_pem, k.private_pem, "", ""));
    JwksCache cache(300);
    require_auth_error([&]{ authenticate(token, make_cfg(), make_jwks_fetcher(k.jwks_json), cache); },
                       AuthErrorCode::TokenInvalid);
}

TEST_CASE("a token whose iss is not a string is refused as an AuthError", "[oidc_verify]")
{
    const auto& k = test_key();
    const std::string token = jwt::create()
        .set_type("JWT")
        .set_key_id(k.kid)
        .set_payload_claim("iss", jwt::claim(json(7)))
        .set_audience("test-audience")
        .set_expires_at(std::chrono::system_clock::now() + std::chrono::minutes{5})
        .sign(jwt::algorithm::rs256(k.public_pem, k.private_pem, "", ""));
    JwksCache cache(300);
    try {
        authenticate(token, make_cfg(), make_jwks_fetcher(k.jwks_json), cache);
        FAIL("Expected AuthError");
    } catch (const AuthError& e) {
        REQUIRE( (e.code == AuthErrorCode::TokenBadIssuer || e.code == AuthErrorCode::TokenInvalid) );
    }
}

TEST_CASE("a failed JWKS refresh is reported as a fetch failure, not unusable key material", "[oidc_verify]")
{
    const auto& k = test_key();
    json stale = json::parse(k.jwks_json);
    stale["keys"][0]["kid"] = "rotated-away";
    const std::string stale_str = stale.dump();

    int calls = 0;
    const HttpFetcher fetch = [&](const std::string&) -> std::string {
        if (++calls == 1) return stale_str;
        throw std::runtime_error("connection reset");
    };
    JwksCache cache(300);
    // Prime the cache with the stale set; a refresh is only attempted against a cached key set
    TokenBuilder primer;
    primer.kid = "rotated-away";
    REQUIRE_NOTHROW( authenticate(primer.build(k), make_cfg(), fetch, cache) );
    try {
        authenticate(TokenBuilder{}.build(k), make_cfg(), fetch, cache);
        FAIL("Expected AuthError");
    } catch (const AuthError& e) {
        REQUIRE( e.code == AuthErrorCode::JwksFetchFailed );
        REQUIRE( std::string(e.what()).find("refresh") != std::string::npos );
    }
}

// ---------------------------------------------------------------------------
// Audit identity: a refusal carries the token's sub only once the signature has been verified (RC4, item 5)

TEST_CASE("a claim policy failure carries the verified sub", "[oidc_verify][audit]")
{
    const auto& k = test_key();
    OidcConfig cfg = make_cfg();
    cfg.required_claims = "scope:contains:never-granted";
    TokenBuilder tb;
    tb.raw_claims.emplace_back("sub", json("alice@example.org"));
    try {
        authenticate(tb.build(k), cfg, make_jwks_fetcher(k.jwks_json));
        FAIL("Expected AuthError");
    } catch (const AuthError& e) {
        REQUIRE( e.code == AuthErrorCode::ClaimPolicyFailed );
        CHECK( e.sub == "alice@example.org" );
    }
}

TEST_CASE("failures before the signature is verified carry no sub", "[oidc_verify][audit]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg();
    TokenBuilder expired;
    expired.exp_secs = -3600;
    expired.raw_claims.emplace_back("sub", json("mallory"));
    TokenBuilder wrong_issuer;
    wrong_issuer.issuer = "https://evil.example.com";
    wrong_issuer.raw_claims.emplace_back("sub", json("mallory"));
    for (const auto& tb : {expired, wrong_issuer}) {
        try {
            authenticate(tb.build(k), cfg, make_jwks_fetcher(k.jwks_json));
            FAIL("Expected AuthError");
        } catch (const AuthError& e) {
            CHECK( e.sub.empty() );
        }
    }
}

// ---------------------------------------------------------------------------
// Embedded NUL in claims (RC4, item 7): C plugins and the claim matcher would disagree about "admin\0x"

TEST_CASE("a signed token with a NUL in a claim value is refused", "[oidc_verify][nul]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg();
    TokenBuilder tb;
    tb.raw_claims.emplace_back("role", json(std::string("admin\0x", 7)));
    require_auth_error([&]{ authenticate(tb.build(k), cfg, make_jwks_fetcher(k.jwks_json)); }, AuthErrorCode::TokenInvalid);
}

TEST_CASE("a NUL in a nested claim value or in a claim name is refused too", "[oidc_verify][nul]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg();
    {
        TokenBuilder tb;
        tb.raw_claims.emplace_back("realm_access", json{{"roles", json::array({"ok", std::string("ad\0min", 6)})}});
        require_auth_error([&]{ authenticate(tb.build(k), cfg, make_jwks_fetcher(k.jwks_json)); }, AuthErrorCode::TokenInvalid);
    }
    {
        TokenBuilder tb;
        tb.raw_claims.emplace_back(std::string("ro\0le", 5), json("x"));
        require_auth_error([&]{ authenticate(tb.build(k), cfg, make_jwks_fetcher(k.jwks_json)); }, AuthErrorCode::TokenInvalid);
    }
}

TEST_CASE("claims without a NUL are unaffected", "[oidc_verify][nul]")
{
    const auto& k = test_key();
    TokenBuilder tb;
    tb.raw_claims.emplace_back("role", json("admin"));
    tb.raw_claims.emplace_back("nested", json{{"a", json::array({"b", "c"})}});
    REQUIRE_NOTHROW( authenticate(tb.build(k), make_cfg(), make_jwks_fetcher(k.jwks_json)) );
}

// ---------------------------------------------------------------------------
// Review follow-ups: what an unauthenticated token can put in a log line, and the provider's own algorithm list

TEST_CASE("an unknown key id is made printable in the error text, on both paths", "[oidc_verify][audit]")
{
    const auto& k = test_key();
    const OidcConfig cfg = make_cfg();
    FetchLog log;
    JwksCache cache(300);
    const std::string hostile = "evil\nFORGED LOG LINE\x01";
    TokenBuilder tb;
    tb.kid = hostile;

    // No cached key set: the first path
    for (int round = 0; round < 2; ++round) { // the second round has the key set cached: the refresh path
        try {
            authenticate(tb.build(k), cfg, log.fetcher(k.jwks_json), cache);
            FAIL("Expected AuthError");
        } catch (const AuthError& e) {
            const std::string what = e.what();
            CHECK( what.find('\n') == std::string::npos );
            CHECK( what.find('\x01') == std::string::npos );
            CHECK( what.find("evil") != std::string::npos );
        }
    }
}

TEST_CASE("a token signed with an algorithm the provider does not allow makes no fetch", "[oidc_verify][fetch_limits]")
{
    const auto& k = test_key();
    OidcConfig cfg = make_cfg("https://test-issuer.example.com", "test-audience", ""); // allowed: RS256 only
    FetchLog log;
    JwksCache cache(300);

    TokenBuilder tb;
    tb.sign_alg = "RS384";
    require_auth_error([&]{ authenticate(tb.build(k), cfg, log.fetcher(k.jwks_json), cache); }, AuthErrorCode::TokenInvalid);
    CHECK( log.urls.empty() );
}
