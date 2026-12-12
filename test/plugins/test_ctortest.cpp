#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include <cstdlib>
#include <string>

#include <c++/UDA.hpp>

// CTORTEST's library writes to stdout and stderr when it is loaded. With UDA_PLUGIN_LAZY_LOAD=1 that happens while the
// server is handling the first request for it, when stdout is the client's connection: the output must be captured
// (PluginOutputCapture) or the client sees a protocol error instead of the data.
//
// Only meaningful, and only run, when the server under test has UDA_PLUGIN_LAZY_LOAD=1: set UDA_TEST_PLUGIN_LAZY_LOAD=1
// here to say so. An eager server loads the library at start, before any capture, and its output corrupts the protocol:
// that is the existing behaviour for such a library, and the reason to load at first use.

namespace {
bool server_is_lazy()
{
    const char* value = std::getenv("UDA_TEST_PLUGIN_LAZY_LOAD");
    return value != nullptr && std::string(value) == "1";
}
} // namespace

TEST_CASE( "A plugin that writes to stdout and stderr when loaded returns its data", "[CTORTEST][plugins]" )
{
#include "setup.inc"

    if (!server_is_lazy()) {
        WARN( "UDA_TEST_PLUGIN_LAZY_LOAD is not 1: not run" );
        return;
    }
    uda::Client client;

    const uda::Result& result = client.get("CTORTEST::get()", "");
    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();
    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(int).name() );
    auto scalar = dynamic_cast<uda::Scalar*>(data);
    REQUIRE( scalar != nullptr );
    REQUIRE( scalar->as<int>() == 42 );
}

TEST_CASE( "The connection stays usable after the load, and the library was loaded once", "[CTORTEST][plugins]" )
{
#include "setup.inc"

    if (!server_is_lazy()) {
        WARN( "UDA_TEST_PLUGIN_LAZY_LOAD is not 1: not run" );
        return;
    }
    uda::Client client;

    for (int i = 0; i < 3; ++i) {
        const uda::Result& result = client.get("CTORTEST::get()", "");
        REQUIRE( result.errorCode() == 0 );
    }

    // each connection is a new server process, so the constructor has run once in it, however many requests
    const uda::Result& runs = client.get("CTORTEST::runs()", "");
    REQUIRE( runs.errorCode() == 0 );
    auto scalar = dynamic_cast<uda::Scalar*>(runs.data());
    REQUIRE( scalar != nullptr );
    REQUIRE( scalar->as<int>() == 1 );

    // and the server still answers requests for other plugins
    const uda::Result& help = client.get("HELP::ping()", "");
    REQUIRE( help.errorCode() == 0 );
}
