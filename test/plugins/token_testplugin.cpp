#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include <cstdlib>

#include <c++/UDA.hpp>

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
