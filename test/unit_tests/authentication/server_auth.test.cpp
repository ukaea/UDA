// Unit tests for check_oidc_client_auth() in source/server/handshake_auth.cpp.
// These tests cover the path-gating logic (version check, auth_mode check, auth_type
// check, null-byte check).  They do NOT reach JWT validation — no RSA keys needed.

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <authentication/jwt_validation.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>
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
    // Message should mention the bad value
    REQUIRE( result.message.find("SAML") != std::string::npos );
}

TEST_CASE("check_oidc_client_auth accepts OIDC and the OAUTH alias as auth_mode spellings", "[server_auth]")
{
    // Both spellings should not fail on the mode check. They WILL fail later (no token),
    // but the error code changes to TokenMissing, not ConfigInvalid.
    for (const std::string& mode : {"OIDC", "OAUTH"}) {
        CLIENT_BLOCK cb = make_client_block(11);
        cb.authenticationBlock.authentication_type = 0; // not bearer — triggers TokenMissing
        const auto result = check_oidc_client_auth(&cb, mode, never_fetch());
        REQUIRE( result.failed );
        REQUIRE( result.error_code == UDA_AUTH_ERR_TOKEN_MISSING );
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
