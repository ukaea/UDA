// Tests for the shared claim-path engine used by both the server-side claim policy
// (UDA_SERVER_OIDC_REQUIRED_CLAIMS) and the plugin-facing authPayloadPath /
// authPayloadContains helpers.

#include <catch2/catch_test_macros.hpp>

#include <authentication/claim_access.h>

using uda::authentication::PayloadType;
using uda::authentication::claim_contains;
using uda::authentication::find_claim;
using uda::authentication::claim_contains_element;
using uda::authentication::claim_contains_word;
using uda::authentication::resolve_claim;
using uda::authentication::split_claim_path;

namespace {

using json = nlohmann::json;

// A payload as jwt_validation.cpp produces one: the token's claims with their JSON types.
PayloadType sample_payload()
{
    return json::parse(R"({
        "sub": "1234",
        "preferred_username": "alice",
        "scope": "openid uda.read profile",
        "realm_access": {"roles": ["uda-user", "offline_access"]},
        "resource_access": {"uda-client": {"roles": ["read", "write"]}},
        "aud": ["uda", "account"],
        "wlcg.groups": ["/uda/users"],
        "wlcg.ver": "1.0",
        "email_verified": true,
        "exp": 1700000000
    })");
}

} // namespace

TEST_CASE("split_claim_path splits on unescaped dots", "[claim_access]")
{
    REQUIRE(split_claim_path("a") == std::vector<std::string>{"a"});
    REQUIRE(split_claim_path("a.b") == std::vector<std::string>{"a", "b"});
    REQUIRE(split_claim_path("a.b.c") == std::vector<std::string>{"a", "b", "c"});
}

TEST_CASE("split_claim_path honours backslash-escaped dots", "[claim_access]")
{
    REQUIRE(split_claim_path(R"(wlcg\.groups)") == std::vector<std::string>{"wlcg.groups"});
    REQUIRE(split_claim_path(R"(a\.b.c)") == std::vector<std::string>{"a.b", "c"});
}

TEST_CASE("resolve_claim reads a flat string claim", "[claim_access]")
{
    const auto payload = sample_payload();
    REQUIRE(resolve_claim(payload, "preferred_username") == "alice");
    REQUIRE(resolve_claim(payload, "sub") == "1234");
}

TEST_CASE("resolve_claim returns nullopt for a missing claim", "[claim_access]")
{
    const auto payload = sample_payload();
    REQUIRE_FALSE(resolve_claim(payload, "no_such_claim").has_value());
    REQUIRE_FALSE(resolve_claim(payload, "").has_value());
}

TEST_CASE("resolve_claim navigates nested objects", "[claim_access]")
{
    const auto payload = sample_payload();
    REQUIRE(resolve_claim(payload, "realm_access.roles") == R"(["uda-user","offline_access"])");
    REQUIRE(resolve_claim(payload, "resource_access.uda-client.roles") == R"(["read","write"])");
}

TEST_CASE("resolve_claim indexes into arrays", "[claim_access]")
{
    const auto payload = sample_payload();
    REQUIRE(resolve_claim(payload, "realm_access.roles[0]") == "uda-user");
    REQUIRE(resolve_claim(payload, "realm_access.roles[1]") == "offline_access");
    REQUIRE(resolve_claim(payload, "resource_access.uda-client.roles[1]") == "write");
    REQUIRE(resolve_claim(payload, "aud[0]") == "uda");
}

TEST_CASE("resolve_claim rejects an out-of-range index", "[claim_access]")
{
    const auto payload = sample_payload();
    REQUIRE_FALSE(resolve_claim(payload, "realm_access.roles[2]").has_value());
    REQUIRE_FALSE(resolve_claim(payload, "aud[99]").has_value());
}

TEST_CASE("resolve_claim rejects navigating into a plain string", "[claim_access]")
{
    const auto payload = sample_payload();
    // preferred_username is not JSON, so there is nothing below it.
    REQUIRE_FALSE(resolve_claim(payload, "preferred_username.anything").has_value());
}

TEST_CASE("resolve_claim rejects a missing nested segment", "[claim_access]")
{
    const auto payload = sample_payload();
    REQUIRE_FALSE(resolve_claim(payload, "realm_access.groups").has_value());
    REQUIRE_FALSE(resolve_claim(payload, "resource_access.other-client.roles").has_value());
}

TEST_CASE("resolve_claim reaches claim names containing literal dots", "[claim_access]")
{
    // This is the SciTokens case: `wlcg.groups` is one claim name, not a path.
    const auto payload = sample_payload();
    REQUIRE(resolve_claim(payload, R"(wlcg\.groups)") == R"(["/uda/users"])");
    REQUIRE(resolve_claim(payload, R"(wlcg\.ver)") == "1.0");
    REQUIRE(resolve_claim(payload, R"(wlcg\.groups[0])") == "/uda/users");

    // Unescaped, the same text is a path into a claim named "wlcg", which does not exist.
    REQUIRE_FALSE(resolve_claim(payload, "wlcg.groups").has_value());
}

TEST_CASE("resolve_claim serialises a non-string leaf", "[claim_access]")
{
    const PayloadType payload = json::parse(R"({"nested": {"count": 3, "flag": true}})");
    REQUIRE(resolve_claim(payload, "nested.count") == "3");
    REQUIRE(resolve_claim(payload, "nested.flag") == "true");
}

TEST_CASE("claim_contains_element matches JSON array members", "[claim_access]")
{
    const json array = json::array({"a", "b"});
    REQUIRE(claim_contains_element(array, "a"));
    REQUIRE(claim_contains_element(array, "b"));
    REQUIRE_FALSE(claim_contains_element(array, "c"));
}

TEST_CASE("claim_contains_element treats a string that looks like an array as a string", "[claim_access]")
{
    // Before claims were kept as JSON, a string claim whose text happened to start with '['
    // was parsed as an array. It is a string, and matches only on whole words.
    const json text = "[\"admin\"]";
    REQUIRE_FALSE(claim_contains_element(text, "admin"));
    REQUIRE(claim_contains_element(text, "[\"admin\"]"));
}

TEST_CASE("claims keep their JSON types", "[claim_access]")
{
    const auto payload = sample_payload();
    const json* verified = find_claim(payload, "email_verified");
    REQUIRE(verified != nullptr);
    REQUIRE(verified->is_boolean());
    const json* exp = find_claim(payload, "exp");
    REQUIRE(exp != nullptr);
    REQUIRE(exp->is_number_integer());
    // As text, a non-string leaf is its JSON serialisation.
    REQUIRE(resolve_claim(payload, "email_verified") == "true");
    REQUIRE(resolve_claim(payload, "exp") == "1700000000");
}

TEST_CASE("find_claim points into the claims without copying", "[claim_access]")
{
    const auto payload = sample_payload();
    const json* roles = find_claim(payload, "realm_access.roles");
    REQUIRE(roles == &payload.at("realm_access").at("roles"));
}

TEST_CASE("claim_contains_word matches whole tokens only", "[claim_access]")
{
    REQUIRE(claim_contains_word("openid uda.read profile", "uda.read"));
    REQUIRE(claim_contains_word("openid uda.read profile", "openid"));
    REQUIRE_FALSE(claim_contains_word("openid uda.read profile", "uda"));
    REQUIRE_FALSE(claim_contains_word("openid uda.read profile", "read"));
}

TEST_CASE("claim_contains covers both array and space-delimited claims", "[claim_access]")
{
    const auto payload = sample_payload();

    // Array claim → element membership
    REQUIRE(claim_contains(payload, "realm_access.roles", "uda-user"));
    REQUIRE_FALSE(claim_contains(payload, "realm_access.roles", "admin"));

    // Space-delimited string claim → word membership, not substring
    REQUIRE(claim_contains(payload, "scope", "uda.read"));
    REQUIRE_FALSE(claim_contains(payload, "scope", "uda"));

    // Missing claim is not a match, and is not an error
    REQUIRE_FALSE(claim_contains(payload, "no_such_claim", "anything"));
}
