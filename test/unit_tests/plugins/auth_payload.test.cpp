// Tests for the plugin-facing claim accessors in plugins/udaPlugin.cpp: authPayloadValue,
// authPayloadPath, authPayloadJSONString and authPayloadContains.

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include <authentication/claims.h>
#include <plugins/udaPlugin.h>

using nlohmann::json;

namespace {

// The plugin interface a server hands to a plugin for a request with these claims.
struct Request {
    uda::authentication::PayloadType claims;
    AUTH_PAYLOAD                     payload{};
    IDAM_PLUGIN_INTERFACE            pi{};

    explicit Request(json c, unsigned short interface_version = 2) : claims(std::move(c))
    {
        payload.auth_payload = &claims;
        pi.interfaceVersion  = interface_version;
        pi.auth_payload      = &payload;
    }
};

json sample_claims()
{
    return json::parse(R"({
        "sub": "f47ac10b",
        "email": "alice@example.com",
        "email_verified": true,
        "exp": 1700000000,
        "scope": "openid uda.read",
        "realm_access": {"roles": ["uda-user", "offline_access"]},
        "wlcg.groups": ["/uda"]
    })");
}

} // namespace

TEST_CASE("authPayloadJSONString returns the claims with their JSON types", "[auth_payload]")
{
    const Request request(sample_claims());
    const char* text = authPayloadJSONString(&request.pi);
    REQUIRE(text != nullptr);

    const json parsed = json::parse(text);
    CHECK(parsed == sample_claims());
    CHECK(parsed.at("exp").is_number_integer());   // not "1700000000"
    CHECK(parsed.at("email_verified").is_boolean());
    CHECK(parsed.at("realm_access").is_object());
}

TEST_CASE("authPayloadPath returns strings unquoted and other values as JSON", "[auth_payload]")
{
    const Request request(sample_claims());
    CHECK(std::string(authPayloadPath("email", &request.pi)) == "alice@example.com");
    CHECK(std::string(authPayloadPath("realm_access.roles", &request.pi)) == R"(["uda-user","offline_access"])");
    CHECK(std::string(authPayloadPath("realm_access.roles[1]", &request.pi)) == "offline_access");
    CHECK(std::string(authPayloadPath("exp", &request.pi)) == "1700000000");
    CHECK(std::string(authPayloadPath(R"(wlcg\.groups[0])", &request.pi)) == "/uda");
    CHECK(authPayloadPath("realm_access.groups", &request.pi) == nullptr);
}

TEST_CASE("authPayloadValue reads a top-level claim by its literal name", "[auth_payload]")
{
    const Request request(sample_claims());
    CHECK(std::string(authPayloadValue("sub", &request.pi)) == "f47ac10b");
    CHECK(std::string(authPayloadValue("email_verified", &request.pi)) == "true");
    CHECK(std::string(authPayloadValue("wlcg.groups", &request.pi)) == R"(["/uda"])");
    CHECK(authPayloadValue("no_such_claim", &request.pi) == nullptr);
}

TEST_CASE("results stay valid while other claims are read", "[auth_payload]")
{
    // A plugin reads the subject, then the roles, then builds a request from both. The
    // first pointer must not have been overwritten by the second call.
    const Request request(sample_claims());
    const char* subject = authPayloadPath("email", &request.pi);
    const char* roles   = authPayloadPath("realm_access.roles", &request.pi);
    const char* expiry  = authPayloadValue("exp", &request.pi);
    const char* all     = authPayloadJSONString(&request.pi);
    (void)authPayloadPath("scope", &request.pi);
    (void)authPayloadPath("realm_access.roles[0]", &request.pi);
    (void)authPayloadValue("email_verified", &request.pi);

    CHECK(std::string(subject) == "alice@example.com");
    CHECK(std::string(roles) == R"(["uda-user","offline_access"])");
    CHECK(std::string(expiry) == "1700000000");
    CHECK(json::parse(all) == sample_claims());
}

TEST_CASE("authPayloadContains tests membership in arrays and words in strings", "[auth_payload]")
{
    const Request request(sample_claims());
    CHECK(authPayloadContains("realm_access.roles", "uda-user", &request.pi));
    CHECK_FALSE(authPayloadContains("realm_access.roles", "admin", &request.pi));
    CHECK(authPayloadContains("scope", "uda.read", &request.pi));
    CHECK_FALSE(authPayloadContains("scope", "uda", &request.pi));
}

TEST_CASE("a request without a verified token has no claims", "[auth_payload]")
{
    const Request empty(json::object());
    CHECK(std::string(authPayloadJSONString(&empty.pi)) == "{}");
    CHECK(authPayloadPath("sub", &empty.pi) == nullptr);

    // A version-1 interface struct ends before auth_payload, so it must not be read.
    const Request v1(sample_claims(), 1);
    CHECK(authPayloadJSONString(&v1.pi) == nullptr);
    CHECK(authPayloadValue("sub", &v1.pi) == nullptr);
}

TEST_CASE("a plugin is called with the lower of its registered and the caller's interface version",
          "[auth_payload]")
{
    // As the client/server protocol version is negotiated: a plugin registered as version 1
    // gets version 1 and keeps working, and a nested call never gets more than its caller.
    PLUGIN_DATA plugin = {};
    plugin.interfaceVersion = 0; // unset registration
    CHECK(udaNegotiatePluginInterfaceVersion(&plugin, UDA_PLUGIN_INTERFACE_VERSION) == 1);
    plugin.interfaceVersion = 1;
    CHECK(udaNegotiatePluginInterfaceVersion(&plugin, UDA_PLUGIN_INTERFACE_VERSION) == 1);
    plugin.interfaceVersion = 2;
    CHECK(udaNegotiatePluginInterfaceVersion(&plugin, UDA_PLUGIN_INTERFACE_VERSION) == 2);
    CHECK(udaNegotiatePluginInterfaceVersion(&plugin, 1) == 1);
    // A plugin that needs a newer interface than this server has is refused, not downgraded.
    plugin.interfaceVersion = UDA_PLUGIN_INTERFACE_VERSION + 1;
    CHECK(udaNegotiatePluginInterfaceVersion(&plugin, UDA_PLUGIN_INTERFACE_VERSION) == 0);

    // And a version-1 plugin is not handed the claims, even though the server filled them in.
    plugin.interfaceVersion = 1;
    const Request request(sample_claims(), udaNegotiatePluginInterfaceVersion(&plugin, UDA_PLUGIN_INTERFACE_VERSION));
    CHECK(authPayloadJSONString(&request.pi) == nullptr);
}

TEST_CASE("claims can be read from several threads at once", "[auth_payload][threads]")
{
    // A plugin may call the accessors from its own threads (the server itself is single-threaded). Many distinct
    // claim names make the cache grow, and rehash, while other threads read.
    json claims = json::object();
    for (int i = 0; i < 400; ++i) {
        claims["claim" + std::to_string(i)] = i + 1000; // not a string: such claims go through the text cache
    }
    const Request request(claims);

    std::atomic<int> wrong{0};
    std::vector<const char*> first(400, nullptr);
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&, t] {
            for (int round = 0; round < 20; ++round) {
                for (int i = 0; i < 400; ++i) {
                    const int k = (i + t * 50) % 400;
                    const char* v = authPayloadValue(("claim" + std::to_string(k)).c_str(), &request.pi);
                    if (v == nullptr || std::string(v) != std::to_string(k + 1000)) {
                        ++wrong;
                    }
                }
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    CHECK(wrong == 0);

    // Pointers stay valid and stable for the life of the claims
    for (int i = 0; i < 400; ++i) {
        const std::string key = "claim" + std::to_string(i);
        const char* a = authPayloadValue(key.c_str(), &request.pi);
        const char* b = authPayloadValue(key.c_str(), &request.pi);
        CHECK(a == b);
    }
}
