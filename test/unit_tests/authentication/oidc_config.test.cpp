#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>
#include <vector>

#include <authentication/auth_error.h>
#include <authentication/oidc_config.h>

using namespace uda::authentication;

namespace {

// RAII env var setter
struct EnvGuard {
    std::string name;
    explicit EnvGuard(const char* n, const char* v) : name(n) { setenv(n, v, 1); }
    ~EnvGuard() { unsetenv(name.c_str()); }
};

// Unset several vars, restore on destruction
struct EnvCleaner {
    std::vector<std::string> names;
    explicit EnvCleaner(std::initializer_list<const char*> ns) {
        for (const char* n : ns) { names.emplace_back(n); unsetenv(n); }
    }
    ~EnvCleaner() { for (const auto& n : names) unsetenv(n.c_str()); }
};

} // namespace

TEST_CASE("OidcConfig::from_env returns secure defaults when no vars are set", "[oidc_config]")
{
    EnvCleaner clean{
        "UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_CLIENT_ID",
        "UDA_SERVER_OIDC_AUDIENCE", "UDA_SERVER_OIDC_JWKS_URI",
        "UDA_SERVER_OIDC_ALLOWED_ALGS", "UDA_SERVER_OIDC_REQUIRED_CLAIMS",
        "UDA_SERVER_OIDC_VERIFY_ISSUER", "UDA_SERVER_OIDC_VERIFY_AUDIENCE",
        "UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS", "UDA_SERVER_OIDC_ALLOW_NO_EXP",
        "UDA_SERVER_KEYCLOAK_REALM", "UDA_SERVER_KEYCLOAK_CLIENT_ID",
    };

    const OidcConfig cfg = OidcConfig::from_env();
    REQUIRE( cfg.allow_no_exp == false );

    REQUIRE( cfg.issuer.empty() );
    REQUIRE( cfg.client_id.empty() );
    REQUIRE( cfg.audience.empty() );
    REQUIRE( cfg.jwks_uri.empty() );
    REQUIRE( cfg.required_claims.empty() );
    REQUIRE( cfg.allowed_algs == std::vector<std::string>{"RS256"} );
    REQUIRE( cfg.verify_issuer == true );
    REQUIRE( cfg.verify_audience == false );
    REQUIRE( cfg.clock_skew_seconds == 60 );
    REQUIRE( cfg.legacy_keycloak_config == false );
}

TEST_CASE("OidcConfig::from_env reads OIDC preferred vars", "[oidc_config]")
{
    EnvCleaner clean{
        "UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_CLIENT_ID",
        "UDA_SERVER_OIDC_AUDIENCE", "UDA_SERVER_OIDC_JWKS_URI",
        "UDA_SERVER_OIDC_ALLOWED_ALGS", "UDA_SERVER_OIDC_REQUIRED_CLAIMS",
        "UDA_SERVER_OIDC_VERIFY_ISSUER", "UDA_SERVER_OIDC_VERIFY_AUDIENCE",
        "UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS",
        "UDA_SERVER_KEYCLOAK_REALM", "UDA_SERVER_KEYCLOAK_CLIENT_ID",
    };

    EnvGuard issuer("UDA_SERVER_OIDC_ISSUER", "https://sso.example.com/realm/test");
    EnvGuard client("UDA_SERVER_OIDC_CLIENT_ID", "my-client");
    EnvGuard aud("UDA_SERVER_OIDC_AUDIENCE", "my-service");
    EnvGuard jwks("UDA_SERVER_OIDC_JWKS_URI", "https://sso.example.com/jwks");
    EnvGuard algs("UDA_SERVER_OIDC_ALLOWED_ALGS", "RS256,RS512");
    EnvGuard claims("UDA_SERVER_OIDC_REQUIRED_CLAIMS", "azp:equals:my-client");
    EnvGuard skew("UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS", "120");

    const OidcConfig cfg = OidcConfig::from_env();

    REQUIRE( cfg.issuer    == "https://sso.example.com/realm/test" );
    REQUIRE( cfg.client_id == "my-client" );
    REQUIRE( cfg.audience  == "my-service" );
    REQUIRE( cfg.jwks_uri  == "https://sso.example.com/jwks" );
    REQUIRE( cfg.required_claims == "azp:equals:my-client" );
    REQUIRE( cfg.clock_skew_seconds == 120 );
    REQUIRE( cfg.legacy_keycloak_config == false );

    const std::vector<std::string> expected_algs = {"RS256", "RS512"};
    REQUIRE( cfg.allowed_algs == expected_algs );
}

TEST_CASE("OidcConfig::from_env sets legacy_keycloak_config when Keycloak vars used", "[oidc_config]")
{
    EnvCleaner clean{
        "UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_CLIENT_ID",
        "UDA_SERVER_KEYCLOAK_REALM", "UDA_SERVER_KEYCLOAK_CLIENT_ID",
    };

    SECTION("Only Keycloak REALM set") {
        EnvGuard realm("UDA_SERVER_KEYCLOAK_REALM", "https://sso.example.com/realm/uda");
        const OidcConfig cfg = OidcConfig::from_env();
        REQUIRE( cfg.issuer == "https://sso.example.com/realm/uda" );
        REQUIRE( cfg.legacy_keycloak_config == true );
    }

    SECTION("Only Keycloak CLIENT_ID set") {
        EnvGuard cid("UDA_SERVER_KEYCLOAK_CLIENT_ID", "uda-client");
        const OidcConfig cfg = OidcConfig::from_env();
        REQUIRE( cfg.client_id == "uda-client" );
        REQUIRE( cfg.legacy_keycloak_config == true );
    }

    SECTION("OIDC_ISSUER takes precedence over Keycloak REALM") {
        EnvGuard realm("UDA_SERVER_KEYCLOAK_REALM", "https://keycloak.example.com/realm");
        EnvGuard oidc("UDA_SERVER_OIDC_ISSUER", "https://preferred.example.com");
        const OidcConfig cfg = OidcConfig::from_env();
        REQUIRE( cfg.issuer == "https://preferred.example.com" );
        REQUIRE( cfg.legacy_keycloak_config == false );
    }
}

TEST_CASE("OidcConfig::from_env verify_audience defaults to true when audience is set", "[oidc_config]")
{
    EnvCleaner clean{
        "UDA_SERVER_OIDC_AUDIENCE", "UDA_SERVER_OIDC_VERIFY_AUDIENCE",
    };

    SECTION("audience set, no verify_audience override") {
        EnvGuard aud("UDA_SERVER_OIDC_AUDIENCE", "my-service");
        const OidcConfig cfg = OidcConfig::from_env();
        REQUIRE( cfg.verify_audience == true );
    }

    SECTION("no audience, no verify_audience override") {
        const OidcConfig cfg = OidcConfig::from_env();
        REQUIRE( cfg.verify_audience == false );
    }

    SECTION("verify_audience=0 overrides default-true when audience set") {
        EnvGuard aud("UDA_SERVER_OIDC_AUDIENCE", "my-service");
        EnvGuard va("UDA_SERVER_OIDC_VERIFY_AUDIENCE", "0");
        const OidcConfig cfg = OidcConfig::from_env();
        REQUIRE( cfg.verify_audience == false );
    }
}

TEST_CASE("OidcConfig::from_env allowed_algs defaults to RS256", "[oidc_config]")
{
    EnvCleaner clean{"UDA_SERVER_OIDC_ALLOWED_ALGS"};

    const OidcConfig cfg = OidcConfig::from_env();
    REQUIRE( cfg.allowed_algs.size() == 1 );
    REQUIRE( cfg.allowed_algs[0] == "RS256" );
}

TEST_CASE("OidcConfig::from_env parses comma-separated allowed_algs", "[oidc_config]")
{
    EnvCleaner clean{"UDA_SERVER_OIDC_ALLOWED_ALGS"};
    EnvGuard algs("UDA_SERVER_OIDC_ALLOWED_ALGS", "RS256,RS384,RS512");

    const OidcConfig cfg = OidcConfig::from_env();
    REQUIRE( cfg.allowed_algs.size() == 3 );
    REQUIRE( cfg.allowed_algs[0] == "RS256" );
    REQUIRE( cfg.allowed_algs[1] == "RS384" );
    REQUIRE( cfg.allowed_algs[2] == "RS512" );
}

TEST_CASE("OidcConfig::from_env refuses a clock skew it cannot use", "[oidc_config]")
{
    // The same rule as clock_skew_seconds in the auth config file: an integer, 0 to 3600.
    EnvCleaner clean{"UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS"};
    for (const char* value : {"-5", "3601", "sixty", "60s", ""}) {
        EnvGuard skew("UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS", value);
        try {
            (void)OidcConfig::from_env();
            FAIL("expected UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS='" << value << "' to be refused");
        } catch (const AuthError& e) {
            REQUIRE( e.code == AuthErrorCode::ConfigInvalid );
        }
    }
    EnvGuard skew("UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS", "0");
    REQUIRE( OidcConfig::from_env().clock_skew_seconds == 0 );
}

TEST_CASE("OidcConfig::from_env refuses an unknown policy", "[oidc_config]")
{
    // A misspelt "none" must not silently become "required", nor the other way round.
    EnvCleaner clean{"UDA_SERVER_OIDC_POLICY"};
    EnvGuard policy("UDA_SERVER_OIDC_POLICY", "nonee");
    try {
        (void)OidcConfig::from_env();
        FAIL("expected the policy to be refused");
    } catch (const AuthError& e) {
        REQUIRE( e.code == AuthErrorCode::ConfigInvalid );
    }
}

TEST_CASE("OidcConfig::from_env parses verify flags case-insensitively and fails safe", "[oidc_config]")
{
    EnvCleaner clean({"UDA_SERVER_OIDC_VERIFY_ISSUER", "UDA_SERVER_OIDC_VERIFY_AUDIENCE",
                      "UDA_SERVER_OIDC_AUDIENCE"});

    SECTION("upper-case TRUE keeps issuer verification on") {
        EnvGuard v("UDA_SERVER_OIDC_VERIFY_ISSUER", "TRUE");
        REQUIRE(OidcConfig::from_env().verify_issuer);
    }
    SECTION("an explicit false value turns it off") {
        EnvGuard v("UDA_SERVER_OIDC_VERIFY_ISSUER", "False");
        REQUIRE_FALSE(OidcConfig::from_env().verify_issuer);
    }
    SECTION("an unrecognised value keeps the secure default") {
        EnvGuard v("UDA_SERVER_OIDC_VERIFY_ISSUER", "enabled");
        REQUIRE(OidcConfig::from_env().verify_issuer);
    }
    SECTION("Yes keeps audience verification on") {
        EnvGuard aud("UDA_SERVER_OIDC_AUDIENCE", "uda");
        EnvGuard v("UDA_SERVER_OIDC_VERIFY_AUDIENCE", "Yes");
        REQUIRE(OidcConfig::from_env().verify_audience);
    }
}

TEST_CASE("OidcConfig::from_env reads UDA_SERVER_OIDC_ALLOW_NO_EXP", "[oidc_config]")
{
    EnvCleaner clean{"UDA_SERVER_OIDC_ALLOW_NO_EXP"};
    {
        EnvGuard allow("UDA_SERVER_OIDC_ALLOW_NO_EXP", "1");
        REQUIRE( OidcConfig::from_env().allow_no_exp );
    }
    {
        EnvGuard deny("UDA_SERVER_OIDC_ALLOW_NO_EXP", "0");
        REQUIRE_FALSE( OidcConfig::from_env().allow_no_exp );
    }
}

// ---------------------------------------------------------------------------
// ca_bundle: the CA(s) trusted for a provider's HTTPS fetches

#include <cstdio>
#include <fstream>

#include <unistd.h>

#include <authentication/http_client.h>

namespace {
// A file that exists, standing in for a PEM bundle: validation checks readability, not content
struct TempFile {
    std::string path;
    TempFile()
    {
        char name[] = "/tmp/uda-ca-bundle-XXXXXX";
        const int fd = mkstemp(name);
        if (fd >= 0) close(fd);
        path = name;
    }
    ~TempFile() { std::remove(path.c_str()); }
};
} // namespace

TEST_CASE("UDA_SERVER_OIDC_CA_BUNDLE is read, and unset means the system store", "[oidc_config][ca_bundle]")
{
    EnvCleaner clean{"UDA_SERVER_OIDC_CA_BUNDLE"};
    CHECK(OidcConfig::from_env().ca_bundle.empty());
    TempFile bundle;
    EnvGuard g("UDA_SERVER_OIDC_CA_BUNDLE", bundle.path.c_str());
    CHECK(OidcConfig::from_env().ca_bundle == bundle.path);
}

TEST_CASE("a ca_bundle that is not a readable file is a configuration fault naming the path", "[oidc_config][ca_bundle]")
{
    OidcConfig cfg;
    cfg.issuer = "https://idp.example";
    cfg.policy_none = true;
    cfg.ca_bundle = "/no/such/dir/bundle.pem";
    try {
        cfg.validate("environment");
        FAIL("expected AuthError");
    } catch (const AuthError& e) {
        CHECK(e.code == AuthErrorCode::ConfigInvalid);
        CHECK(std::string(e.what()).find("/no/such/dir/bundle.pem") != std::string::npos); // for the operator's log
    }
    cfg.ca_bundle = "/tmp"; // a directory is not a bundle either
    CHECK_THROWS_AS(cfg.validate("environment"), AuthError);

    TempFile bundle;
    cfg.ca_bundle = bundle.path;
    CHECK_NOTHROW(cfg.validate("environment"));
}

TEST_CASE("the auth config file takes ca_bundle per provider, and the variable is the default", "[oidc_config][ca_bundle]")
{
    TempFile own, shared;
    EnvCleaner clean{"UDA_SERVER_OIDC_CA_BUNDLE", "UDA_SERVER_AUTH_CONFIG"};
    const std::string toml = "[[oidc.provider]]\nissuer = \"https://a.example\"\naudience = \"x\"\nca_bundle = \"" + own.path +
                             "\"\n[[oidc.provider]]\nissuer = \"https://b.example\"\naudience = \"x\"\n";
    const auto config = AuthConfig::from_toml(toml, "auth.toml");
    CHECK(config.providers[0].ca_bundle == own.path);
    CHECK(config.providers[1].ca_bundle.empty());

    // load() applies the variable under the file, without making it a conflict with the file
    const std::string file = "/tmp/uda-auth-ca-test.toml";
    std::ofstream(file) << toml;
    EnvGuard cfg_path("UDA_SERVER_AUTH_CONFIG", file.c_str());
    EnvGuard bundle("UDA_SERVER_OIDC_CA_BUNDLE", shared.path.c_str());
    const auto loaded = AuthConfig::load();
    CHECK(loaded.providers[0].ca_bundle == own.path);    // the provider's own wins
    CHECK(loaded.providers[1].ca_bundle == shared.path); // the default fills the gap
    std::remove(file.c_str());
}

TEST_CASE("HttpOptions has no CA bundle by default", "[oidc_config][ca_bundle]")
{
    CHECK(HttpOptions{}.ca_bundle.empty());
}
