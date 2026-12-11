#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include <c++/UDA.hpp>
#include <client/accAPI.h>

#include <cerrno>
#include <cstdlib>
#include <fstream>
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

// Plugins calling a legacy plugin, or a legacy plugin calling another (the deprecated API's state lives in
// libuda_plugins_legacy, which must be connected to the host for each call). All need TESTPLUGIN as well as LEGACYTEST
// registered. On Linux these pass regardless, through symbol interposition; they discriminate on macOS and Windows.

namespace {

// Number of times text occurs in the server's log files. UDA_TEST_SERVER_LOG_DIR is the log directory of the server
// under test: the server's own setting (UDA_LOG in udaserver.cfg), deliberately not this client's UDA_LOG, which could
// make the test pass on lines the client process logged itself. The server logs these lines at ERROR level, so the
// default configuration is enough. A test that cannot see the log fails rather than skips, so the guard cannot silently
// not run; set UDA_TEST_NO_SERVER_LOG=1 to opt out explicitly (when the server's log is not readable here).
int server_log_count(const std::string& text)
{
    const char* dir = std::getenv("UDA_TEST_SERVER_LOG_DIR");
    if (dir == nullptr || dir[0] == '\0') {
        const char* opt_out = std::getenv("UDA_TEST_NO_SERVER_LOG");
        if (opt_out != nullptr && std::string(opt_out) == "1") {
            return -1;
        }
        FAIL("UDA_TEST_SERVER_LOG_DIR (the log directory of the server under test, not the client's UDA_LOG) is not "
             "set: cannot check the server log. Set it, or set UDA_TEST_NO_SERVER_LOG=1 to skip these checks");
    }
    int count = 0;
    for (const char* name : {"Debug.dbg", "DebugServer.log", "Error.log", "Error.err", "Access.log"}) {
        std::ifstream in(std::string(dir) + "/" + name);
        std::string line;
        while (std::getline(in, line)) {
            if (line.find(text) != std::string::npos) {
                ++count;
            }
        }
    }
    return count;
}

bool stack_has(const std::string& msg)
{
    UDA_ERROR_STACK* errors = getUdaServerErrorStack();
    for (unsigned int i = 0; errors != nullptr && i < errors->nerrors; ++i) {
        if (std::string(errors->idamerror[i].msg) == msg) {
            return true;
        }
    }
    return false;
}

// A request that fails with the legacy child's "legacy raise", then a successful legacy request on the same
// connection that must not inherit it
void check_nested_raise(const std::string& request)
{
    uda::Client client;

    REQUIRE_THROWS( client.get(request, "") );
    REQUIRE( stack_has("legacy raise") );

    const uda::Result& result = client.get("LEGACYTEST::log()", "");
    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    auto data = dynamic_cast<uda::Scalar*>(result.data());
    REQUIRE( data != nullptr );
    REQUIRE( data->as<int>() == 42 );
}

void check_nested_log(const std::string& request)
{
    const std::string line = "legacy log line from LEGACYTEST::log()";
    const int before = server_log_count(line);

    uda::Client client;
    const uda::Result& result = client.get(request, "");
    REQUIRE( result.errorCode() == 0 );
    auto data = dynamic_cast<uda::Scalar*>(result.data());
    REQUIRE( data != nullptr );
    REQUIRE( data->as<int>() == 42 );

    if (before >= 0) {
        REQUIRE( server_log_count(line) > before );    // the child's log reached the server's log
    }
}

} // namespace

TEST_CASE( "A nested call (dispatched by the plugin) into a legacy plugin returns its errors and leaves none", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"
    check_nested_raise("TESTPLUGIN::plugin(signal='LEGACYTEST::raise()', source='')");
}

TEST_CASE( "udaCallPlugin into a legacy plugin returns its errors and leaves none", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"
    check_nested_raise("TESTPLUGIN::call_legacy_raise()");
}

TEST_CASE( "A legacy plugin calling a legacy plugin returns the child's errors and leaves none", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"
    check_nested_raise("LEGACYTEST::callraise()");
}

TEST_CASE( "Two levels of nested legacy calls return the innermost errors and leave none", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"
    check_nested_raise("LEGACYTEST::callcallraise()");
}

TEST_CASE( "A legacy child's log reaches the server log when called by a legacy plugin", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"
    check_nested_log("LEGACYTEST::calllog()");
}

TEST_CASE( "A legacy child's log reaches the server log when called by a v2 plugin", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"
    check_nested_log("TESTPLUGIN::call_legacy_log()");
}

// The parent's own pending error and log must survive a nested legacy call (Begin saves, End restores)
TEST_CASE( "A legacy parent keeps its pending error and its log across a nested legacy call", "[LEGACYTEST][plugins]" )
{
#include "setup.inc"

    const std::string line = "legacy parent log line after child";
    const int before = server_log_count(line);

    uda::Client client;
    REQUIRE_THROWS( client.get("LEGACYTEST::parentpending()", "") );

    UDA_ERROR_STACK* errors = getUdaServerErrorStack();
    REQUIRE( errors != nullptr );
    int child = -1;
    int pending = -1;
    for (unsigned int i = 0; i < errors->nerrors; ++i) {
        const std::string msg = errors->idamerror[i].msg;
        if (msg == "legacy raise" && child < 0) child = static_cast<int>(i);
        if (msg == "parent pending" && pending < 0) pending = static_cast<int>(i);
    }
    REQUIRE( child >= 0 );
    REQUIRE( pending >= 0 );
#if defined(__APPLE__) || defined(_WIN32)
    // Where the shim is in effect (libuda_plugins_legacy keeps the plugin's errors), the child's records are
    // appended to the interface as the nested call returns and the parent's pending ones when the parent ends.
    // On Linux and other ELF platforms the plugin's addIdamError() binds to the host's own stack by interposition,
    // so records keep the order they were raised in and the order is not asserted.
    REQUIRE( child < pending );
#endif

    if (before >= 0) {
        REQUIRE( server_log_count(line) > before );
    }
}
