// Tests for the TOML auth config (AuthConfig::from_toml / load), provider selection
// (select_provider) and verification against more than one identity provider.

#include "auth_test_helpers.h"

#include <catch2/generators/catch_generators.hpp>
#include <cstdio>
#include <fstream>
#include <unistd.h>

#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>
#include <server/handshake_auth.h>
#include <authentication/auth_log.h>
#include <logging/logging.h>

namespace {

const RsaTestKey& key_a()
{
    static const RsaTestKey key = generate_rsa_test_key("key-a");
    return key;
}

const RsaTestKey& key_b()
{
    static const RsaTestKey key = generate_rsa_test_key("key-b");
    return key;
}

const std::string ISSUER_A = "https://idp-a.example.com/realms/uda";
const std::string ISSUER_B = "https://idp-b.example.org";

// Two providers, each with its own keys, audience and claim policy.
const std::string TWO_PROVIDERS = R"(
[[oidc.provider]]
name = "a"
issuer = "https://idp-a.example.com/realms/uda"
jwks_uri = "https://idp-a.example.com/jwks"
audience = "test-audience"

[[oidc.provider]]
name = "b"
issuer = "https://idp-b.example.org"
jwks_uri = "https://idp-b.example.org/jwks"
required_claims = ["scope:contains_word:uda.read", "azp:equals:test-client"]
clock_skew_seconds = 30
)";

// Serves each provider's JWKS from its own URL, and nothing else.
HttpFetcher two_provider_fetcher()
{
    return [](const std::string& url) -> std::string {
        if (url == "https://idp-a.example.com/jwks") return key_a().jwks_json;
        if (url == "https://idp-b.example.org/jwks") return key_b().jwks_json;
        throw std::runtime_error("unexpected fetch: " + url);
    };
}

std::string token_from(const std::string& issuer, const RsaTestKey& key)
{
    TokenBuilder builder;
    builder.issuer = issuer;
    builder.kid    = key.kid;
    return builder.build(key);
}

// The message of the ConfigInvalid error parsing `toml` throws.
std::string config_error_for(const std::string& toml)
{
    try {
        (void)AuthConfig::from_toml(toml, "auth.toml");
    } catch (const AuthError& e) {
        REQUIRE(e.code == AuthErrorCode::ConfigInvalid);
        return e.what();
    }
    FAIL("expected AuthError(ConfigInvalid) for:\n" << toml);
    return {};
}

bool contains(const std::string& haystack, const std::string& needle)
{
    return haystack.find(needle) != std::string::npos;
}

// A temporary file holding `text`, removed at the end of the scope.
struct TempFile {
    std::string path;
    explicit TempFile(const std::string& text)
    {
        char name[] = "/tmp/uda-auth-config-XXXXXX";
        const int fd = mkstemp(name);
        REQUIRE(fd >= 0);
        close(fd);
        path = name;
        std::ofstream(path) << text;
    }
    ~TempFile() { std::remove(path.c_str()); }
};

} // namespace

// ---------------------------------------------------------------------------
// Parsing

TEST_CASE("a single provider parses with defaults", "[auth_config]")
{
    const auto config = AuthConfig::from_toml(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
audience = "uda"
)", "auth.toml");

    REQUIRE(config.source == "auth.toml");
    REQUIRE(config.providers.size() == 1);
    const auto& p = config.providers[0];
    CHECK(p.name == "https://idp.example.com"); // defaults to the issuer
    CHECK(p.issuer == "https://idp.example.com");
    CHECK(p.audience == "uda");
    CHECK(p.verify_audience);                    // on because an audience is set
    CHECK(p.verify_issuer);
    CHECK(p.allowed_algs == std::vector<std::string>{"RS256"});
    CHECK(p.clock_skew_seconds == 60);
    CHECK_FALSE(p.policy_none);
    CHECK_FALSE(p.allow_no_exp); // tokens without exp are refused by default
}

TEST_CASE("allow_no_exp opts one provider in to tokens without exp", "[auth_config]")
{
    const auto config = AuthConfig::from_toml(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
audience = "uda"
allow_no_exp = true

[[oidc.provider]]
issuer = "https://idp-b.example.org"
audience = "uda"
)", "auth.toml");
    REQUIRE(config.providers.size() == 2);
    CHECK(config.providers[0].allow_no_exp);
    CHECK_FALSE(config.providers[1].allow_no_exp);
}

TEST_CASE("several providers parse, each with its own settings", "[auth_config]")
{
    const auto config = AuthConfig::from_toml(TWO_PROVIDERS, "auth.toml");
    REQUIRE(config.providers.size() == 2);
    CHECK(config.providers[0].name == "a");
    CHECK(config.providers[0].jwks_uri == "https://idp-a.example.com/jwks");
    CHECK(config.providers[1].name == "b");
    CHECK(config.providers[1].required_claims == "scope:contains_word:uda.read;azp:equals:test-client");
    CHECK(config.providers[1].clock_skew_seconds == 30);
    CHECK_FALSE(config.providers[1].verify_audience); // no audience given
}

TEST_CASE("required_claims accepts one semicolon-separated string", "[auth_config]")
{
    const auto config = AuthConfig::from_toml(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
required_claims = "groups:contains:/uda;scope:contains_word:uda.read"
)", "auth.toml");
    CHECK(config.providers[0].required_claims == "groups:contains:/uda;scope:contains_word:uda.read");
}

TEST_CASE("allowed_algs and policy none are read", "[auth_config]")
{
    const auto config = AuthConfig::from_toml(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
allowed_algs = ["RS256", "ES256"]
policy = "none"
)", "auth.toml");
    CHECK(config.providers[0].allowed_algs == std::vector<std::string>{"RS256", "ES256"});
    CHECK(config.providers[0].policy_none);
}

TEST_CASE("an unknown key is an error, with its location", "[auth_config]")
{
    // A misspelt required_claims must not leave the provider without a policy.
    const auto msg = config_error_for(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
audience = "uda"
requried_claims = ["groups:contains:/uda"]
)");
    CHECK(contains(msg, "requried_claims"));
    CHECK(contains(msg, "auth.toml:2"));
}

TEST_CASE("unknown sections are errors", "[auth_config]")
{
    CHECK(contains(config_error_for("[tls]\nmode = \"server\"\n"), "unknown key 'tls'"));
    CHECK(contains(config_error_for("[oidc]\nproviders = []\n"), "unknown key 'providers'"));
}

TEST_CASE("a value of the wrong type is an error", "[auth_config]")
{
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
audience = 5
)"), "'audience' must be a string"));
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
audience = "uda"
verify_issuer = "yes"
)"), "'verify_issuer' must be true or false"));
}

TEST_CASE("a provider needs an issuer and a claim policy", "[auth_config]")
{
    CHECK(contains(config_error_for("[[oidc.provider]]\naudience = \"uda\"\n"), "'issuer' is required"));
    CHECK(contains(config_error_for("[[oidc.provider]]\nissuer = \"https://idp.example.com\"\n"),
                   "no claim policy"));
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
policy = "lenient"
)"), "'policy' must be"));
}

TEST_CASE("required_claims rules are checked when the file is read", "[auth_config]")
{
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
required_claims = ["groups:containz:/uda"]
)"), "required_claims"));
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
required_claims = ["groups:contains:/uda;scope:exists", "azp:exists"]
)"), "one rule per array element"));
}

TEST_CASE("a required_claims value with no rules is not a claim policy", "[auth_config][claim_policy]")
{
    // ";" and whitespace parse to zero rules, so they must be treated as unset: refused
    // unless the policy is explicitly none, exactly as an empty string is.
    const std::string value = GENERATE(as<std::string>{}, ";", " ", " ; ", ";;", "\t");
    CAPTURE(value);

    SECTION("TOML string") {
        const std::string toml = "[[oidc.provider]]\nissuer = \"https://idp.example.com\"\n"
                                 "required_claims = \"" + value + "\"\n";
        CHECK(contains(config_error_for(toml), "no claim policy"));
    }
    SECTION("TOML string with policy none is still accepted") {
        const std::string toml = "[[oidc.provider]]\nissuer = \"https://idp.example.com\"\n"
                                 "policy = \"none\"\nrequired_claims = \"" + value + "\"\n";
        const AuthConfig cfg = AuthConfig::from_toml(toml, "test");
        REQUIRE(cfg.providers.size() == 1);
        CHECK(cfg.providers[0].policy_none);
    }
    SECTION("environment") {
        EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_AUDIENCE",
                         "UDA_SERVER_OIDC_REQUIRED_CLAIMS", "UDA_SERVER_OIDC_POLICY"};
        EnvGuard issuer("UDA_SERVER_OIDC_ISSUER", "https://idp.example.com");
        EnvGuard claims("UDA_SERVER_OIDC_REQUIRED_CLAIMS", value.c_str());
        try {
            (void)AuthConfig::load();
            FAIL("expected a rule-less required_claims to be refused");
        } catch (const AuthError& e) {
            CHECK(e.code == AuthErrorCode::ConfigInvalid);
            CHECK(contains(e.what(), "no claim policy"));
        }
    }
}

TEST_CASE("a rule-less required_claims from the environment: legacy azp still enforced", "[auth_config][claim_policy]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_CLIENT_ID",
                     "UDA_SERVER_OIDC_AUDIENCE", "UDA_SERVER_OIDC_REQUIRED_CLAIMS", "UDA_SERVER_OIDC_POLICY",
                     "UDA_SERVER_KEYCLOAK_REALM", "UDA_SERVER_KEYCLOAK_CLIENT_ID"};
    EnvGuard issuer("UDA_SERVER_OIDC_ISSUER", ISSUER_A.c_str());
    EnvGuard client("UDA_SERVER_KEYCLOAK_CLIENT_ID", "uda-client");
    EnvGuard claims("UDA_SERVER_OIDC_REQUIRED_CLAIMS", ";");

    AuthConfig config = AuthConfig::load();
    REQUIRE(config.providers.size() == 1);
    OidcConfig& provider = config.providers[0];
    CHECK(provider.legacy_keycloak_config);
    CHECK(provider.has_claim_policy());   // the legacy client-id policy
    CHECK_FALSE(provider.has_required_claims());
    provider.jwks_uri = "https://idp-a.example.com/jwks";
    provider.verify_audience = false;

    JwksCache cache;
    TokenBuilder good;
    good.issuer = ISSUER_A;
    good.kid    = key_a().kid;
    good.azp    = "uda-client";
    CHECK_NOTHROW(authenticate(good.build(key_a()), provider, two_provider_fetcher(), cache));

    TokenBuilder bad = good;
    bad.azp = "someone-else";
    require_auth_error([&] { (void)authenticate(bad.build(key_a()), provider, two_provider_fetcher(), cache); },
                       AuthErrorCode::ClaimPolicyFailed);
}

TEST_CASE("policy none with a rule-less required_claims from the environment", "[auth_config][claim_policy]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_CLIENT_ID",
                     "UDA_SERVER_OIDC_AUDIENCE", "UDA_SERVER_OIDC_REQUIRED_CLAIMS", "UDA_SERVER_OIDC_POLICY",
                     "UDA_SERVER_KEYCLOAK_REALM", "UDA_SERVER_KEYCLOAK_CLIENT_ID"};
    EnvGuard issuer("UDA_SERVER_OIDC_ISSUER", ISSUER_A.c_str());
    EnvGuard claims("UDA_SERVER_OIDC_REQUIRED_CLAIMS", ";");
    EnvGuard policy("UDA_SERVER_OIDC_POLICY", "none");

    AuthConfig config = AuthConfig::load();
    REQUIRE(config.providers.size() == 1);
    OidcConfig& provider = config.providers[0];
    CHECK(provider.policy_none);
    CHECK_FALSE(provider.has_claim_policy());
    provider.jwks_uri = "https://idp-a.example.com/jwks";

    // The "policy is none" warning goes to auth.log on every authentication.
    const std::string dir = "./";
    const std::string log = dir + "auth.log";
    std::remove(log.c_str());
    openAuthLog(dir.c_str(), "w");
    const LOG_LEVEL saved = udaGetLogLevel();
    udaSetLogLevel(UDA_LOG_WARN);

    JwksCache cache;
    CHECK_NOTHROW(authenticate(token_from(ISSUER_A, key_a()), provider, two_provider_fetcher(), cache));

    udaSetLogLevel(saved);
    closeAuthLog();
    std::ifstream in(log);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    std::remove(log.c_str());
    CHECK(contains(text, "claim policy is 'none'"));
}

TEST_CASE("providers must be distinguishable by issuer", "[auth_config]")
{
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
name = "one"
issuer = "https://idp.example.com"
audience = "uda"
[[oidc.provider]]
name = "two"
issuer = "https://idp.example.com"
audience = "uda"
)"), "duplicate issuer"));
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
name = "same"
issuer = "https://idp-1.example.com"
audience = "uda"
[[oidc.provider]]
name = "same"
issuer = "https://idp-2.example.com"
audience = "uda"
)"), "duplicate provider name"));
}

TEST_CASE("verify_issuer = false is only allowed for a single provider", "[auth_config]")
{
    CHECK_NOTHROW(AuthConfig::from_toml(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
audience = "uda"
verify_issuer = false
)", "auth.toml"));
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
issuer = "https://idp-1.example.com"
audience = "uda"
verify_issuer = false
[[oidc.provider]]
issuer = "https://idp-2.example.com"
audience = "uda"
)"), "verify_issuer = false"));
}

TEST_CASE("structural problems are reported", "[auth_config]")
{
    CHECK(contains(config_error_for(""), "[oidc] section"));
    CHECK(contains(config_error_for("[oidc]\n"), "at least one [[oidc.provider]]"));
    CHECK(contains(config_error_for(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
audience = "uda"
clock_skew_seconds = -1
)"), "clock_skew_seconds"));
    // A TOML syntax error names the file and line.
    CHECK(contains(config_error_for("[[oidc.provider]]\nissuer = \"unterminated\n"), "auth.toml:2"));
}

// ---------------------------------------------------------------------------
// Loading: file or environment, never both

TEST_CASE("without UDA_SERVER_AUTH_CONFIG the environment gives exactly one provider", "[auth_config]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_AUDIENCE"};
    EnvGuard issuer("UDA_SERVER_OIDC_ISSUER", "https://idp.example.com");
    EnvGuard audience("UDA_SERVER_OIDC_AUDIENCE", "uda");

    const auto config = AuthConfig::load();
    CHECK(config.source == "environment");
    REQUIRE(config.providers.size() == 1);
    CHECK(config.providers[0].issuer == "https://idp.example.com");
    CHECK(config.providers[0].name == "https://idp.example.com");
}

TEST_CASE("an environment provider is validated when it is loaded, as a file provider is", "[auth_config]")
{
    // Not on the first token: a server with no claim policy, or a malformed one, fails
    // its configuration check the same way whichever way it was configured.
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_AUDIENCE",
                     "UDA_SERVER_OIDC_REQUIRED_CLAIMS", "UDA_SERVER_OIDC_POLICY"};
    EnvGuard issuer("UDA_SERVER_OIDC_ISSUER", "https://idp.example.com");
    SECTION("no claim policy") {
        try {
            (void)AuthConfig::load();
            FAIL("expected the missing claim policy to be refused");
        } catch (const AuthError& e) {
            CHECK(e.code == AuthErrorCode::ConfigInvalid);
            CHECK(contains(e.what(), "no claim policy"));
        }
    }
    SECTION("malformed required claims") {
        EnvGuard claims("UDA_SERVER_OIDC_REQUIRED_CLAIMS", "groups:containz:/uda");
        try {
            (void)AuthConfig::load();
            FAIL("expected the malformed rule to be refused");
        } catch (const AuthError& e) {
            CHECK(e.code == AuthErrorCode::ConfigInvalid);
            CHECK(contains(e.what(), "REQUIRED_CLAIMS"));
        }
    }
}

TEST_CASE("UDA_SERVER_AUTH_CONFIG loads the TOML file", "[auth_config]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG"};
    TempFile file(TWO_PROVIDERS);
    EnvGuard path("UDA_SERVER_AUTH_CONFIG", file.path.c_str());

    const auto config = AuthConfig::load();
    CHECK(config.source == file.path);
    CHECK(config.providers.size() == 2);
}

TEST_CASE("the file and per-provider environment variables together are an error", "[auth_config]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_AUDIENCE"};
    TempFile file(TWO_PROVIDERS);
    EnvGuard path("UDA_SERVER_AUTH_CONFIG", file.path.c_str());
    EnvGuard audience("UDA_SERVER_OIDC_AUDIENCE", "uda");

    try {
        (void)AuthConfig::load();
        FAIL("expected a conflict error");
    } catch (const AuthError& e) {
        CHECK(e.code == AuthErrorCode::ConfigInvalid);
        CHECK(contains(e.what(), "UDA_SERVER_OIDC_AUDIENCE"));
    }
}

TEST_CASE("UDA_SERVER_OIDC_ALLOW_NO_EXP alongside the file is a conflict, not silently ignored", "[auth_config]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_ALLOW_NO_EXP"};
    TempFile file(TWO_PROVIDERS);
    EnvGuard path("UDA_SERVER_AUTH_CONFIG", file.path.c_str());
    EnvGuard allow("UDA_SERVER_OIDC_ALLOW_NO_EXP", "1");

    try {
        (void)AuthConfig::load();
        FAIL("expected a conflict error");
    } catch (const AuthError& e) {
        CHECK(e.code == AuthErrorCode::ConfigInvalid);
        CHECK(contains(e.what(), "UDA_SERVER_OIDC_ALLOW_NO_EXP"));
    }
}

TEST_CASE("an environment-only configuration refuses tokens without exp by default", "[auth_config]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_ALLOW_NO_EXP", "UDA_SERVER_OIDC_ISSUER",
                     "UDA_SERVER_OIDC_AUDIENCE"};
    EnvGuard issuer("UDA_SERVER_OIDC_ISSUER", "https://idp.example.com");
    EnvGuard audience("UDA_SERVER_OIDC_AUDIENCE", "uda");

    const auto config = AuthConfig::load();
    REQUIRE(config.providers.size() == 1);
    CHECK_FALSE(config.providers[0].allow_no_exp);
}

TEST_CASE("process-wide settings may be set alongside the file", "[auth_config]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_SERVER_OIDC_ALLOW_HTTP"};
    TempFile file(TWO_PROVIDERS);
    EnvGuard path("UDA_SERVER_AUTH_CONFIG", file.path.c_str());
    EnvGuard allow_http("UDA_SERVER_OIDC_ALLOW_HTTP", "1");
    CHECK_NOTHROW(AuthConfig::load());
}

TEST_CASE("an unreadable config file is a configuration error", "[auth_config]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG"};
    EnvGuard path("UDA_SERVER_AUTH_CONFIG", "/nonexistent/uda/auth.toml");
    require_auth_error([] { (void)AuthConfig::load(); }, AuthErrorCode::ConfigInvalid);
}

// ---------------------------------------------------------------------------
// Provider selection

TEST_CASE("with one provider, selection does not look at the token", "[select_provider]")
{
    const auto config = AuthConfig::from_toml(R"(
[[oidc.provider]]
issuer = "https://idp.example.com"
audience = "uda"
)", "auth.toml");
    // Not even a JWT: verification, not selection, is what rejects it.
    CHECK(&select_provider(config, "not-a-token") == &config.providers[0]);
}

TEST_CASE("with several providers, the token's issuer selects one", "[select_provider]")
{
    const auto config = AuthConfig::from_toml(TWO_PROVIDERS, "auth.toml");
    CHECK(select_provider(config, token_from(ISSUER_A, key_a())).name == "a");
    CHECK(select_provider(config, token_from(ISSUER_B, key_b())).name == "b");
}

TEST_CASE("an issuer that is not configured is refused as a bad issuer", "[select_provider]")
{
    const auto config = AuthConfig::from_toml(TWO_PROVIDERS, "auth.toml");
    require_auth_error([&] { (void)select_provider(config, token_from("https://evil.example", key_a())); },
                       AuthErrorCode::TokenBadIssuer);
    // Exact match only: a trailing slash is a different issuer.
    require_auth_error([&] { (void)select_provider(config, token_from(ISSUER_B + "/", key_b())); },
                       AuthErrorCode::TokenBadIssuer);
}

TEST_CASE("a token with no issuer, or not a JWT at all, is refused", "[select_provider]")
{
    const auto config = AuthConfig::from_toml(TWO_PROVIDERS, "auth.toml");
    const std::string no_iss = jwt::create()
        .set_type("JWT")
        .set_audience("test-audience")
        .sign(jwt::algorithm::rs256(key_a().public_pem, key_a().private_pem, "", ""));
    require_auth_error([&] { (void)select_provider(config, no_iss); }, AuthErrorCode::TokenBadIssuer);
    require_auth_error([&] { (void)select_provider(config, "not-a-token"); }, AuthErrorCode::TokenInvalid);
}

// ---------------------------------------------------------------------------
// Verification against the selected provider

TEST_CASE("each provider verifies its own tokens", "[multi_provider]")
{
    const auto config = AuthConfig::from_toml(TWO_PROVIDERS, "auth.toml");
    const auto fetch  = two_provider_fetcher();
    JwksCache cache(300);

    const std::string token_a = token_from(ISSUER_A, key_a());
    const auto claims_a = authenticate(token_a, select_provider(config, token_a), fetch, cache);
    CHECK(claims_a.at("iss") == ISSUER_A);

    const std::string token_b = token_from(ISSUER_B, key_b());
    const auto claims_b = authenticate(token_b, select_provider(config, token_b), fetch, cache);
    CHECK(claims_b.at("iss") == ISSUER_B);
}

TEST_CASE("an unverified issuer only chooses; the chosen provider's keys still decide", "[multi_provider]")
{
    // A token that claims provider A's issuer but is signed with provider B's key is
    // matched to A, and A's keys reject it.
    const auto config = AuthConfig::from_toml(TWO_PROVIDERS, "auth.toml");
    JwksCache cache(300);
    TokenBuilder builder;
    builder.issuer = ISSUER_A;
    builder.kid    = key_a().kid; // even naming A's key id does not help
    const std::string forged = builder.build(key_b());

    const auto& provider = select_provider(config, forged);
    REQUIRE(provider.name == "a");
    require_auth_error([&] { (void)authenticate(forged, provider, two_provider_fetcher(), cache); },
                       AuthErrorCode::TokenInvalid);
}

TEST_CASE("a single provider refuses another issuer's token before fetching anything", "[multi_provider]")
{
    // A genuine token from an issuer this server does not trust. Its key id means nothing
    // here, so it must be refused on issuer (707), not reported as an unknown key (704),
    // and without discovery or a key-set fetch on its behalf.
    const auto config = AuthConfig::from_toml(R"(
[[oidc.provider]]
issuer   = "https://idp-a.example.com/realms/uda"
jwks_uri = "https://idp-a.example.com/jwks"
audience = "test-audience"
)", "auth.toml");
    JwksCache cache(300);
    int fetches = 0;
    const HttpFetcher counting = [&](const std::string& url) {
        ++fetches;
        return two_provider_fetcher()(url);
    };

    const std::string foreign = token_from(ISSUER_B, key_b());
    require_auth_error([&] { (void)authenticate(foreign, select_provider(config, foreign), counting, cache); },
                       AuthErrorCode::TokenBadIssuer);
    CHECK(fetches == 0);

    // The provider's own tokens are unaffected.
    const std::string own = token_from(ISSUER_A, key_a());
    CHECK(authenticate(own, select_provider(config, own), counting, cache).at("iss") == ISSUER_A);
}

TEST_CASE("each provider applies its own claim policy", "[multi_provider]")
{
    const auto config = AuthConfig::from_toml(TWO_PROVIDERS, "auth.toml");
    JwksCache cache(300);
    TokenBuilder builder;
    builder.issuer = ISSUER_B;
    builder.kid    = key_b().kid;
    builder.scope  = "openid"; // provider b requires uda.read
    const std::string token = builder.build(key_b());

    require_auth_error([&] { (void)authenticate(token, select_provider(config, token), two_provider_fetcher(), cache); },
                       AuthErrorCode::ClaimPolicyFailed);
}

// ---------------------------------------------------------------------------
// The server gate, end to end

TEST_CASE("the server gate verifies against the provider the token names", "[multi_provider]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_ALLOW_TOKEN_WITHOUT_TLS", "UDA_SERVER_TLS_MODE"};
    TempFile file(TWO_PROVIDERS);
    EnvGuard path("UDA_SERVER_AUTH_CONFIG", file.path.c_str());
    EnvGuard allow("UDA_ALLOW_TOKEN_WITHOUT_TLS", "1"); // no TLS in a unit test
    global_jwks_cache().clear();

    const std::string token = token_from(ISSUER_B, key_b());
    std::vector<unsigned char> storage(token.begin(), token.end());
    CLIENT_BLOCK cb{};
    cb.version = 11;
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = static_cast<unsigned int>(storage.size());
    cb.authenticationBlock.payload = storage.data();

    const auto result = uda::server::check_oidc_client_auth(&cb, "OIDC", two_provider_fetcher());
    REQUIRE_FALSE(result.failed);
    CHECK(result.provider_name == "b");
    CHECK(result.clock_skew_seconds == 30);
    CHECK(result.auth_payload.at("iss") == ISSUER_B);
    CHECK(result.auth_payload.at("exp").is_number()); // claims keep their JSON types
}

TEST_CASE("the server gate refuses an issuer it does not trust", "[multi_provider]")
{
    EnvCleaner clean{"UDA_SERVER_AUTH_CONFIG", "UDA_ALLOW_TOKEN_WITHOUT_TLS", "UDA_SERVER_TLS_MODE"};
    TempFile file(TWO_PROVIDERS);
    EnvGuard path("UDA_SERVER_AUTH_CONFIG", file.path.c_str());
    EnvGuard allow("UDA_ALLOW_TOKEN_WITHOUT_TLS", "1");

    const std::string token = token_from("https://evil.example", key_a());
    std::vector<unsigned char> storage(token.begin(), token.end());
    CLIENT_BLOCK cb{};
    cb.version = 11;
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = static_cast<unsigned int>(storage.size());
    cb.authenticationBlock.payload = storage.data();

    const auto result = uda::server::check_oidc_client_auth(&cb, "OIDC", [](const std::string& url) -> std::string {
        throw std::runtime_error("no fetch may happen for an untrusted issuer: " + url);
    });
    REQUIRE(result.failed);
    CHECK(result.error_code == UDA_AUTH_ERR_TOKEN_BAD_ISSUER);
}
