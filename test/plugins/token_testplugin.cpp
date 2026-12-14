#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include <cstdlib>

#include <c++/UDA.hpp>
#include <client/accAPI.h>

// A server without authentication must not keep the bearer token a client sends: plugins read the client block, and
// the token is a replayable credential. These need the per-connection TLS server and the client's UDA_AUTH_TOKEN that
// test/auth/run_token_discard_test.sh sets up, so only AuthTokenNotKept runs them.

TEST_CASE( "A server without authentication does not give the client's token to plugins", "[plugins][TESTPLUGIN][authtoken]" )
{
    REQUIRE( std::getenv("UDA_AUTH_TOKEN") != nullptr ); // the client sends one: without it the check proves nothing

    uda::Client client;

    // The first request and the ones after it, on the one connection
    for (int i = 0; i < 3; ++i) {
        const uda::Result& result = client.get("TESTPLUGIN::authtoken()", "");
        REQUIRE( result.errorCode() == 0 );
        auto* scalar = dynamic_cast<uda::Scalar*>(result.data());
        REQUIRE( scalar != nullptr );
        CHECK( scalar->as<int>() == 0 );
    }
}

// Item 6: with a token set the client does not use its file cache. The script (run_token_discard_test.sh) points
// UDA_CACHE_DIR at an empty directory and checks it afterwards; with UDA_AUTH_TOKEN unset the same test is its control
// and the directory fills.
TEST_CASE( "A client with a token set does not cache", "[plugins][TESTPLUGIN][cache]" )
{
    uda::Client client;
    udaSetProperty("fileCache");
    for (int i = 0; i < 2; ++i) {
        const uda::Result& result = client.get("TESTPLUGIN::test0()", "");
        REQUIRE( result.errorCode() == 0 );
    }
}
