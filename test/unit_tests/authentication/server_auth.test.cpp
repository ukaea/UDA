// Unit tests for check_oidc_client_auth() in source/server/handshake_auth.cpp.
// These tests cover the path-gating logic (version check, auth_mode check, auth_type
// check, null-byte check).  They do NOT reach JWT validation — no RSA keys needed.

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <cstring>
#include <string>
#include <vector>

#include <authentication/jwt_validation.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>
#include <authentication/refusal_log.h>
#include <server/handshake_auth.h>

using namespace uda::server;
using uda::authentication::HttpFetcher;

namespace {

// Null fetcher — should never be called by the tests in this file since they all
// fail before reaching the token-validation step.
HttpFetcher never_fetch()
{
    return [](const std::string& url) -> std::string {
        throw std::runtime_error("HTTP fetcher called unexpectedly in server_auth test: " + url);
    };
}

// Set an environment variable for the life of a scope.
struct ScopedEnv {
    std::string name;
    ScopedEnv(const char* n, const char* v) : name(n) { setenv(n, v, 1); }
    ~ScopedEnv() { unsetenv(name.c_str()); }
};

// Build a minimal CLIENT_BLOCK with sensible defaults for protocol-11 clients.
CLIENT_BLOCK make_client_block(int version = 11)
{
    CLIENT_BLOCK cb{};
    cb.version = version;
    cb.timeout = 60;
    return cb;
}

} // namespace

// ---------------------------------------------------------------------------
// auth_mode validation

TEST_CASE("check_oidc_client_auth returns ConfigInvalid for unknown auth_mode", "[server_auth]")
{
    CLIENT_BLOCK cb = make_client_block(11);
    const auto result = check_oidc_client_auth(&cb, "SAML", never_fetch());
    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_CONFIG_INVALID );
    // The client is not told what the server was configured with
    REQUIRE( result.message.find("SAML") == std::string::npos );
    REQUIRE( result.message.find("misconfigured") != std::string::npos );
    REQUIRE( result.message.find("[reason=OIDC_CONFIG_INVALID]") != std::string::npos );
}

TEST_CASE("check_oidc_client_auth accepts only OIDC as an auth_mode spelling", "[server_auth]")
{
    // OIDC gets past the mode check (and fails later, with TokenMissing, as the block is not bearer).
    {
        CLIENT_BLOCK cb = make_client_block(11);
        cb.authenticationBlock.authentication_type = 0;
        const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
        REQUIRE( result.failed );
        REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_MISSING );
    }
    // The old OAUTH alias is gone.
    {
        CLIENT_BLOCK cb = make_client_block(11);
        cb.authenticationBlock.authentication_type = 0;
        const auto result = check_oidc_client_auth(&cb, "OAUTH", never_fetch());
        REQUIRE( result.failed );
        REQUIRE( result.error_code == UDA_AUTH_ERR_CONFIG_INVALID );
    }
}

// ---------------------------------------------------------------------------
// Old-client version check

TEST_CASE("check_oidc_client_auth returns TokenMissing for old protocol client", "[server_auth]")
{
    CLIENT_BLOCK cb = make_client_block(7);
    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_MISSING );
    // Message must contain both "protocol" and "upgrade" to be actionable
    REQUIRE( result.message.find("protocol") != std::string::npos );
    REQUIRE( result.message.find("upgrade") != std::string::npos );
}

TEST_CASE("check_oidc_client_auth version 10 client also fails with TokenMissing", "[server_auth]")
{
    CLIENT_BLOCK cb = make_client_block(10);
    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_MISSING );
}

// ---------------------------------------------------------------------------
// Missing bearer token (version-11 client, wrong authentication_type)

TEST_CASE("check_oidc_client_auth returns TokenMissing when authentication_type is not bearer", "[server_auth]")
{
    CLIENT_BLOCK cb = make_client_block(11);
    cb.authenticationBlock.authentication_type = 0; // not UDA_AUTHENTICATION_BEARER
    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_MISSING );
}

// ---------------------------------------------------------------------------
// Null byte in payload

TEST_CASE("check_oidc_client_auth returns TokenMissing when payload pointer is null", "[server_auth]")
{
    CLIENT_BLOCK cb = make_client_block(11);
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = 32;
    cb.authenticationBlock.payload = nullptr; // null pointer with nonzero length

    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_MISSING );
}

TEST_CASE("check_oidc_client_auth returns TokenInvalid when bearer token contains null byte", "[server_auth]")
{
    // Payload with an embedded null: "abc\0def"
    std::vector<unsigned char> payload = {'a', 'b', 'c', '\0', 'd', 'e', 'f'};

    CLIENT_BLOCK cb = make_client_block(11);
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = static_cast<unsigned int>(payload.size());
    cb.authenticationBlock.payload = payload.data();

    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_INVALID );
}

TEST_CASE("check_oidc_client_auth null byte at start of payload is rejected", "[server_auth]")
{
    std::vector<unsigned char> payload = {'\0', 'e', 'y', 'J'};

    CLIENT_BLOCK cb = make_client_block(11);
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = static_cast<unsigned int>(payload.size());
    cb.authenticationBlock.payload = payload.data();

    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_INVALID );
}

// ---------------------------------------------------------------------------
// Successful path through gating (reaches token validation, fails on bad config)

TEST_CASE("check_oidc_client_auth passes gating and fails at token validation with no env config", "[server_auth]")
{
    // This test exercises the gating checks passing (v11 client, OIDC mode, bearer type, no null bytes).
    // With no UDA_SERVER_OIDC_* env vars set it will reach authenticate() and fail with
    // ConfigInvalid — which is correct behaviour and confirms the gating didn't reject early.
    // The connection here is not TLS, so the cleartext opt-in is needed to get that far.
    ScopedEnv allow("UDA_ALLOW_TOKEN_WITHOUT_TLS", "1");
    const std::string fake_token = "eyJhbGciOiJSUzI1NiJ9.e30.fake";

    std::vector<unsigned char> payload(fake_token.begin(), fake_token.end());

    CLIENT_BLOCK cb = make_client_block(11);
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = static_cast<unsigned int>(payload.size());
    cb.authenticationBlock.payload = payload.data();

    const auto result = check_oidc_client_auth(&cb, "OIDC", [](const std::string&) { return "{}"; });
    REQUIRE( result.failed );
    // The error should be config or token-related, not a gating error
    REQUIRE( result.error_code != 999 );
    REQUIRE( result.error_code >= 700 );
    REQUIRE( result.error_code <= 712 );
}

// ---------------------------------------------------------------------------
// Bearer tokens over a connection without TLS

namespace {

CLIENT_BLOCK bearer_block(std::vector<unsigned char>& storage)
{
    const std::string token = "eyJhbGciOiJSUzI1NiJ9.e30.fake";
    storage.assign(token.begin(), token.end());
    CLIENT_BLOCK cb = make_client_block(11);
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = static_cast<unsigned int>(storage.size());
    cb.authenticationBlock.payload = storage.data();
    return cb;
}

} // namespace

TEST_CASE("a bearer token on a connection without TLS is refused by default", "[server_auth]")
{
    unsetenv("UDA_ALLOW_TOKEN_WITHOUT_TLS");
    ScopedEnv tls_off("UDA_SERVER_TLS_MODE", "off");
    std::vector<unsigned char> storage;
    const CLIENT_BLOCK cb = bearer_block(storage);

    // Refused before any configuration is read or any key fetched.
    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_TLS_ERR_CONFIG_INVALID );
    REQUIRE( result.message.find("not encrypted") != std::string::npos );
    REQUIRE( result.message.find("UDA_ALLOW_TOKEN_WITHOUT_TLS") == std::string::npos ); // no hint to override it
}

TEST_CASE("UDA_ALLOW_TOKEN_WITHOUT_TLS opts in to tokens without TLS", "[server_auth]")
{
    ScopedEnv tls_off("UDA_SERVER_TLS_MODE", "off");
    ScopedEnv allow("UDA_ALLOW_TOKEN_WITHOUT_TLS", "1");
    std::vector<unsigned char> storage;
    const CLIENT_BLOCK cb = bearer_block(storage);

    // Past the TLS check; fails later, on the missing provider configuration.
    const auto result = check_oidc_client_auth(&cb, "OIDC", [](const std::string&) { return "{}"; });
    REQUIRE( result.failed );
    REQUIRE( result.error_code != UDA_TLS_ERR_CONFIG_INVALID );
}

TEST_CASE("an explicit UDA_ALLOW_TOKEN_WITHOUT_TLS=0 keeps the refusal", "[server_auth]")
{
    ScopedEnv tls_off("UDA_SERVER_TLS_MODE", "off");
    ScopedEnv allow("UDA_ALLOW_TOKEN_WITHOUT_TLS", "0");
    std::vector<unsigned char> storage;
    const CLIENT_BLOCK cb = bearer_block(storage);

    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    REQUIRE( result.error_code == UDA_TLS_ERR_CONFIG_INVALID );
}


// ---------------------------------------------------------------------------
// What the server keeps of the bearer token (server/auth_block_scrub.h)
// ---------------------------------------------------------------------------

#include <server/auth_block_scrub.h>

TEST_CASE("scrub_authentication_block empties the block and clears the flag", "[server_auth][scrub]")
{
    CLIENT_BLOCK cb{};
    cb.clientFlags = CLIENTFLAG_AUTHENTICATE | CLIENTFLAG_CLOSEDOWN;
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = 5;
    cb.authenticationBlock.payload = static_cast<unsigned char*>(calloc(6, 1));
    memcpy(cb.authenticationBlock.payload, "token", 5);

    scrub_authentication_block(&cb);

    CHECK(cb.authenticationBlock.payload == nullptr);
    CHECK(cb.authenticationBlock.payload_length == 0);
    CHECK(cb.authenticationBlock.authentication_type == 0);
    CHECK((cb.clientFlags & CLIENTFLAG_AUTHENTICATE) == 0);
    CHECK((cb.clientFlags & CLIENTFLAG_CLOSEDOWN) != 0); // other flags are left alone
}

TEST_CASE("scrub_authentication_block of an empty block is harmless", "[server_auth][scrub]")
{
    CLIENT_BLOCK cb{};
    scrub_authentication_block(&cb);
    CHECK(cb.authenticationBlock.payload == nullptr);
}

TEST_CASE("serverAuthConfigured is false for an unset or empty UDA_SERVER_AUTHENTICATION", "[server_auth][scrub]")
{
    unsetenv("UDA_SERVER_AUTHENTICATION");
    CHECK_FALSE(serverAuthConfigured());
    setenv("UDA_SERVER_AUTHENTICATION", "", 1);
    CHECK_FALSE(serverAuthConfigured());
    setenv("UDA_SERVER_AUTHENTICATION", "OIDC", 1);
    CHECK(serverAuthConfigured());
    unsetenv("UDA_SERVER_AUTHENTICATION");
}


// ---------------------------------------------------------------------------
// What a refused client is told, and what only the operator sees

namespace {

std::string base64url(const std::string& in)
{
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    unsigned v = 0;
    int bits = 0;
    for (unsigned char c : in) {
        v = (v << 8) | c;
        bits += 8;
        while (bits >= 6) {
            out += tbl[(v >> (bits - 6)) & 63];
            bits -= 6;
        }
    }
    if (bits > 0) {
        out += tbl[(v << (6 - bits)) & 63];
    }
    return out;
}

// A token with the right shape and a bogus signature: enough to reach the issuer check, which is made on the
// unverified claims before anything is fetched.
std::string unsigned_token_from(const std::string& issuer)
{
    return base64url(R"({"alg":"RS256","kid":"k1"})") + "." + base64url("{\"iss\":\"" + issuer + "\"}") + ".c2ln";
}

std::string read_file(const std::string& path)
{
    std::ifstream in(path);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

TEST_CASE("an issuer mismatch does not tell the client the configured issuer, but the refusal log does", "[server_auth][client_message]")
{
    ScopedEnv allow("UDA_ALLOW_TOKEN_WITHOUT_TLS", "1");
    ScopedEnv issuer("UDA_SERVER_OIDC_ISSUER", "https://configured-secret-issuer.example");
    ScopedEnv policy("UDA_SERVER_OIDC_POLICY", "none");
    unsetenv("UDA_SERVER_AUTH_CONFIG");

    const std::string token = unsigned_token_from("https://some-other-issuer.example");
    std::vector<unsigned char> storage(token.begin(), token.end());
    CLIENT_BLOCK cb = make_client_block(11);
    cb.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    cb.authenticationBlock.payload_length = static_cast<unsigned int>(storage.size());
    cb.authenticationBlock.payload = storage.data();

    const std::string dir = "./";
    const std::string log = dir + "refused_requests.log";
    std::remove(log.c_str());
    uda::authentication::open_refusal_log(dir.c_str());
    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    uda::authentication::close_refusal_log();
    const std::string record = read_file(log);
    std::remove(log.c_str());

    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_BAD_ISSUER );
    CHECK( result.message.find("configured-secret-issuer") == std::string::npos );
    CHECK( result.message.find("some-other-issuer") == std::string::npos );
    CHECK( result.message.find("[reason=OIDC_TOKEN_BAD_ISSUER]") != std::string::npos );
    CHECK( record.find("configured-secret-issuer") != std::string::npos ); // the operator still gets the detail
}

TEST_CASE("an invalid auth config file path is not shown to the client, but the refusal log has it", "[server_auth][client_message]")
{
    ScopedEnv allow("UDA_ALLOW_TOKEN_WITHOUT_TLS", "1");
    ScopedEnv cfgpath("UDA_SERVER_AUTH_CONFIG", "/nonexistent/secret-place/auth.toml");
    std::vector<unsigned char> storage;
    const CLIENT_BLOCK cb = bearer_block(storage);

    const std::string dir = "./";
    const std::string log = dir + "refused_requests.log";
    std::remove(log.c_str());
    uda::authentication::open_refusal_log(dir.c_str());
    const auto result = check_oidc_client_auth(&cb, "OIDC", never_fetch());
    uda::authentication::close_refusal_log();
    const std::string record = read_file(log);
    std::remove(log.c_str());

    REQUIRE( result.failed );
    REQUIRE( result.error_code == UDA_AUTH_ERR_CONFIG_INVALID );
    CHECK( result.message.find("secret-place") == std::string::npos );
    CHECK( result.message.find("misconfigured") != std::string::npos );
    CHECK( record.find("secret-place") != std::string::npos );
}

TEST_CASE("every client message ends with its reason code and names nothing of the server", "[server_auth][client_message]")
{
    using uda::authentication::RefusalReason;
    for (const auto r : {RefusalReason::OidcTokenMissing, RefusalReason::OidcTokenExpired, RefusalReason::OidcTokenInvalid,
                         RefusalReason::OidcTokenBadIssuer, RefusalReason::OidcTokenBadAudience,
                         RefusalReason::OidcClaimPolicyFailed, RefusalReason::OidcConfigInvalid,
                         RefusalReason::OidcDiscoveryFailed, RefusalReason::OidcJwksFetchFailed,
                         RefusalReason::OidcIdpUnreachable, RefusalReason::OidcTokenWithoutTls,
                         RefusalReason::ClientProtocolTooOld}) {
        const std::string m = uda::authentication::client_message(r);
        const std::string suffix = std::string(" [reason=") + uda::authentication::reason_code_str(r) + "]";
        INFO(m);
        REQUIRE( m.size() > suffix.size() );
        CHECK( m.compare(m.size() - suffix.size(), suffix.size(), suffix) == 0 );
        CHECK( m.find('/') == std::string::npos );      // no paths or URLs
        CHECK( m.find("UDA_SERVER") == std::string::npos ); // no server settings
    }
}

TEST_CASE("wipe overwrites a string's bytes", "[server_auth][scrub]")
{
    std::string token = "header.payload.signature";
    const char* where = token.data();
    wipe(token);
    CHECK(token.size() == 24);
    for (std::size_t i = 0; i < token.size(); ++i) {
        CHECK(where[i] == '\0');
    }
}
