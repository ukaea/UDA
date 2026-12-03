#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include <c++/UDA.hpp>
#include <client/accAPI.h>

#include <cerrno>
#include <cstring>
#include <string>

// LEGACYTEST uses only the deprecated plugin API (libuda_plugins_legacy). Its errors must reach the client with their
// own codes and messages, exactly once, rather than as the server's generic fallback.

namespace {

void require_server_error(uda::Client& client, const std::string& request, int code, const std::string& msg)
{
    // ServerException or, for small codes such as errno values, ProtocolException (see generate_exception())
    REQUIRE_THROWS( client.get(request, "") );

    UDA_ERROR_STACK* errors = getUdaServerErrorStack();
    REQUIRE( errors != nullptr );
    REQUIRE( errors->nerrors > 0 );
    REQUIRE( errors->idamerror[0].code == code );
    REQUIRE( std::string(errors->idamerror[0].msg) == msg );

    int count = 0;
    for (unsigned int i = 0; i < errors->nerrors; ++i) {
        if (std::string(errors->idamerror[i].msg) == msg) {
            ++count;
        }
    }
    REQUIRE( count == 1 );
}

} // namespace

TEST_CASE( "Deprecated RAISE_PLUGIN_ERROR reaches the client", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"

    uda::Client client;
    require_server_error(client, "LEGACYTEST::raise()", 999, "legacy raise");
}

TEST_CASE( "Deprecated RAISE_PLUGIN_ERROR_AND_EXIT reaches the client once", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"

    uda::Client client;
    require_server_error(client, "LEGACYTEST::raiseAndExit()", 999, "legacy raise and exit");
}

TEST_CASE( "Deprecated addIdamError system error keeps a single strerror suffix", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"

    uda::Client client;
    require_server_error(client, "LEGACYTEST::systemError()", ENOENT,
                         std::string("legacy system error; ") + strerror(ENOENT));
}

TEST_CASE( "Deprecated FIND_REQUIRED_INT_VALUE reaches the client", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"

    uda::Client client;
    require_server_error(client, "LEGACYTEST::required()", 999, "Required argument 'value' not given");
}

TEST_CASE( "Deprecated UDA_LOG and printDataBlock do not disturb a successful request", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("LEGACYTEST::log()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    auto data = dynamic_cast<uda::Scalar*>(result.data());
    REQUIRE( data != nullptr );
    REQUIRE( data->as<int>() == 42 );
}
