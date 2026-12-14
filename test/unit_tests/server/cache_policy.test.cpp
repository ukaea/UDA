// The server cache must not be used once the server authenticates callers: a cached reply carries no record of whom
// it was made for. The decision is a pure function of UDA_SERVER_AUTHENTICATION, so it is tested directly (a test with
// two sessions against memcached needs a live memcached, which the unit tests do not have).

#include <catch2/catch_test_macros.hpp>

#include <cache/memcache.hpp>

using uda::cache::cache_allowed_with_authentication;

TEST_CASE("the server cache is allowed only when authentication is off", "[cache_policy]")
{
    CHECK(cache_allowed_with_authentication(nullptr));
    CHECK(cache_allowed_with_authentication(""));
    for (const char* mode : {"OIDC", "oidc", "OAUTH", "anything"}) {
        INFO(mode);
        CHECK_FALSE(cache_allowed_with_authentication(mode));
    }
}
