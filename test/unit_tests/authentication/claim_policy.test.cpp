#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <stdexcept>
#include <string>
#include <unordered_map>

#include <authentication/claim_policy.h>

using namespace uda::authentication;
// Claims as the verifier produces them: JSON with the token's types.
using Payload = nlohmann::json;
using nlohmann::json;

// ---------------------------------------------------------------------------
// parse() — structural tests

TEST_CASE("ClaimPolicy::parse accepts empty spec", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("");
    REQUIRE( p.empty() );
}

TEST_CASE("ClaimPolicy::parse accepts single exists rule", "[claim_policy]")
{
    REQUIRE_NOTHROW( ClaimPolicy::parse("sub:exists") );
}

TEST_CASE("ClaimPolicy::parse accepts multiple rules separated by semicolons", "[claim_policy]")
{
    REQUIRE_NOTHROW( ClaimPolicy::parse("sub:exists;azp:equals:my-client;scope:contains_word:read") );
}

TEST_CASE("ClaimPolicy::parse rejects malformed rule (no op)", "[claim_policy]")
{
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub"), std::invalid_argument );
}

TEST_CASE("ClaimPolicy::parse rejects unknown op", "[claim_policy]")
{
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:unknown_op:value"), std::invalid_argument );
}

TEST_CASE("ClaimPolicy::parse rejects op that requires value but has none", "[claim_policy]")
{
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:equals"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:contains"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:contains_word"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:contains_any"), std::invalid_argument );
}

TEST_CASE("ClaimPolicy::parse accepts exists with no value", "[claim_policy]")
{
    REQUIRE_NOTHROW( ClaimPolicy::parse("sub:exists") );
}

TEST_CASE("ClaimPolicy::parse refuses an exists rule that carries a value", "[claim_policy]")
{
    // exists checks presence only; a value would be silently dropped, leaving a rule that
    // looks stricter than it is ("groups:exists:admin" accepts a token with other groups).
    REQUIRE_THROWS_AS( ClaimPolicy::parse("groups:exists:admin"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("scope:exists:nope"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:EXISTS:x"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("a:exists;groups:exists:admin"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("https://example.com/roles:exists:admin"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("urn:example:groups:exists:a:b"), std::invalid_argument );

    // Namespaced names still work, bare and with the other ops.
    REQUIRE_NOTHROW( ClaimPolicy::parse("https://example.com/roles:exists") );
    REQUIRE_NOTHROW( ClaimPolicy::parse("urn:example:groups:EXISTS") );
    REQUIRE_NOTHROW( ClaimPolicy::parse("https://example.com/roles:contains:admin") );
    REQUIRE_NOTHROW( ClaimPolicy::parse(" sub:exists ; scope:contains_word:read ") );
}

TEST_CASE("ClaimPolicy::parse refuses a rule ending in a colon", "[claim_policy]")
{
    // A trailing colon would be dropped, quietly changing the value ("a:" read as "a").
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:equals:a:"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:contains_any:a,b:"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:exists:"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:equals:"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:equals:a: ; b:exists"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("https://example.com/roles:contains:admin:"), std::invalid_argument );

    // Colons inside a value, and namespaced names, are unaffected.
    REQUIRE_NOTHROW( ClaimPolicy::parse("sub:equals:a:b") );
    REQUIRE_NOTHROW( ClaimPolicy::parse("https://example.com/roles:exists") );
    REQUIRE_NOTHROW( ClaimPolicy::parse("urn:example:groups:equals:x:y") );
}

TEST_CASE("ClaimPolicy::parse is case-insensitive for op names", "[claim_policy]")
{
    REQUIRE_NOTHROW( ClaimPolicy::parse("sub:EXISTS") );
    REQUIRE_NOTHROW( ClaimPolicy::parse("sub:Equals:val") );
    REQUIRE_NOTHROW( ClaimPolicy::parse("sub:CONTAINS_WORD:word") );
}

// ---------------------------------------------------------------------------
// check() — exists

TEST_CASE("ClaimPolicy::check exists — present", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("sub:exists");
    Payload payload{{"sub", "user123"}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check exists — missing", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("sub:exists");
    Payload payload{{"iss", "https://example.com"}};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
    REQUIRE_FALSE( err.empty() );
}

// ---------------------------------------------------------------------------
// check() — equals

TEST_CASE("ClaimPolicy::check equals — match", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("azp:equals:my-client");
    Payload payload{{"azp", "my-client"}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check equals — mismatch", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("azp:equals:my-client");
    Payload payload{{"azp", "other-client"}};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
    REQUIRE( err.find("azp") != std::string::npos );
}

TEST_CASE("ClaimPolicy::check equals — claim missing", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("azp:equals:my-client");
    Payload payload{};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
}

// ---------------------------------------------------------------------------
// check() — contains (array element or whitespace-delimited token)

TEST_CASE("ClaimPolicy::check contains — JSON array with matching element", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("roles:contains:uda-user");
    // JSON array string, as stored in PayloadType by the payload serialisation
    Payload payload{{"roles", json::parse(R"(["uda-user","uda-admin"])")}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check contains — JSON array without element", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("roles:contains:uda-user");
    Payload payload{{"roles", json::parse(R"(["uda-admin","uda-reader"])")}};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check contains — plain string token match", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("scope:contains:read");
    Payload payload{{"scope", "profile read openid"}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check contains — plain string substring is not a match", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("group:contains:uda");
    std::string err;
    REQUIRE_FALSE( p.check(Payload{{"group", "not-uda-user"}}, err) );
    REQUIRE_FALSE( p.check(Payload{{"group", "nonuda"}}, err) );
    REQUIRE( p.check(Payload{{"group", "uda"}}, err) );
}

TEST_CASE("ClaimPolicy::parse accepts a URL-namespaced claim path", "[claim_policy]")
{
    // Dots in the claim name are escaped, as for any claim name containing a literal dot.
    const ClaimPolicy p = ClaimPolicy::parse(R"(https://example\.com/roles:contains:uda)");
    std::string err;
    REQUIRE( p.check(Payload{{"https://example.com/roles", json::parse(R"(["uda"])")}}, err) );
    REQUIRE_FALSE( p.check(Payload{{"https://example.com/roles", json::parse(R"(["other"])")}}, err) );
}

TEST_CASE("ClaimPolicy::parse still rejects an unknown op", "[claim_policy]")
{
    REQUIRE_THROWS_AS( ClaimPolicy::parse("sub:bogus:x"), std::invalid_argument );
}

TEST_CASE("ClaimPolicy::parse rejects a mistyped op even when a later field names an op", "[claim_policy]")
{
    // Read as path "groups:containz" + exists, this would accept any token with that
    // (non-existent) claim missing... or worse, silently weaken the rule.
    REQUIRE_THROWS_AS( ClaimPolicy::parse("groups:containz:exists"), std::invalid_argument );
    REQUIRE_THROWS_AS( ClaimPolicy::parse("email:equls:equals"), std::invalid_argument );
}

TEST_CASE("ClaimPolicy::parse accepts a URN-namespaced claim path", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("urn:example:groups:contains:uda");
    std::string err;
    REQUIRE( p.check(Payload{{"urn:example:groups", json::parse(R"(["uda"])")}}, err) );
}

TEST_CASE("ClaimPolicy::parse keeps colons in a value after a URL path", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse(R"(https://example\.com:8443/id:equals:a:b)");
    std::string err;
    REQUIRE( p.check(Payload{{"https://example.com:8443/id", "a:b"}}, err) );
}

TEST_CASE("ClaimPolicy::check contains_any — trims spaces around options", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("roles:contains_any:uda-user, uda-admin");
    std::string err;
    REQUIRE( p.check(Payload{{"roles", json::parse(R"(["uda-admin"])")}}, err) );
}

// ---------------------------------------------------------------------------
// check() — contains_word (whitespace-delimited token in scope-style claim)

TEST_CASE("ClaimPolicy::check contains_word — word present", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("scope:contains_word:uda.read");
    Payload payload{{"scope", "profile uda.read openid"}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check contains_word — substring not accepted as word", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("scope:contains_word:read");
    Payload payload{{"scope", "profile uda.read openid"}};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check contains_word — exact word match", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("scope:contains_word:read");
    Payload payload{{"scope", "profile read openid"}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

// ---------------------------------------------------------------------------
// check() — contains_any

TEST_CASE("ClaimPolicy::check contains_any — at least one element matches", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("roles:contains_any:uda-user,uda-admin");
    Payload payload{{"roles", json::parse(R"(["uda-user"])")}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check contains_any — none match", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("roles:contains_any:uda-user,uda-admin");
    Payload payload{{"roles", json::parse(R"(["other-role"])")}};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
}

// ---------------------------------------------------------------------------
// check() — nested dot-path resolution

TEST_CASE("ClaimPolicy::check resolves nested path realm_access.roles", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("realm_access.roles:contains:uda-user");
    // Keycloak-style nested claim
    Payload payload{{"realm_access", json::parse(R"({"roles":["uda-user","offline_access"]})")}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check rejects when nested path missing", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("realm_access.roles:contains:uda-user");
    Payload payload{{"realm_access", json::parse(R"({"other_field":["something"]})")}};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::check rejects when root key missing for nested path", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("realm_access.roles:contains:uda-user");
    Payload payload{};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
}

// ---------------------------------------------------------------------------
// check() — multiple rules, short-circuit on first failure

TEST_CASE("ClaimPolicy::check short-circuits on first failing rule", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("azp:equals:good-client;scope:contains_word:read");
    Payload payload{{"azp", "bad-client"}, {"scope", "read"}};
    std::string err;
    REQUIRE_FALSE( p.check(payload, err) );
    REQUIRE( err.find("azp") != std::string::npos );
}

TEST_CASE("ClaimPolicy::check all rules must pass", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("azp:equals:good-client;scope:contains_word:read");
    Payload payload{{"azp", "good-client"}, {"scope", "profile read openid"}};
    std::string err;
    REQUIRE( p.check(payload, err) );
}

TEST_CASE("ClaimPolicy::parse ignores whitespace around rules, paths and ops", "[claim_policy]")
{
    const ClaimPolicy p = ClaimPolicy::parse("azp:equals:uda; scope : contains_word :read ");
    std::string err;
    REQUIRE( p.check(Payload{{"azp", "uda"}, {"scope", "openid read"}}, err) );
}
