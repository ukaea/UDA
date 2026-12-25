// A get that fails without an error code must throw, not return an empty result. The client fails this way when it
// cannot open its logs, so no server is needed.
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

#include <client/accAPI.h>
#include <client/udaGetAPI.h>
#include <wrappers/c++/client.hpp>

TEST_CASE("get throws when the request fails with error code 0", "[cpp][get]")
{
    setenv("UDA_LOG", "/nonexistent-uda-log-directory/", 1);
    setenv("UDA_LOG_LEVEL", "DEBUG", 1);

    const int handle = idamGetAPI("HELP::help()", "");
    REQUIRE(handle < 0);
    REQUIRE(getIdamErrorCode(handle) == 0);

    uda::Client client;
    CHECK_THROWS_AS(client.get("HELP::help()", ""), uda::UDAException);
}
