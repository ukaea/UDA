// idamClientAPI() and idamClientFileAPI() (the entry points of the Fortran and IDL wrappers) build their request from a
// source string held in a char array. They must hand it to the request builder as a string, not read its bytes as a pointer.
// No server is needed: the call fails to connect, and must say so rather than crash.
#include <catch2/catch_test_macros.hpp>

#include <client/accAPI.h>
#include <client/clientAPI.h>

namespace {

// Nothing listens on port 1 of the loopback interface
void point_at_refused_port()
{
    putIdamServerHost("localhost");
    putIdamServerPort(1);
}

} // namespace

TEST_CASE("idamClientAPI reports a refused connection as an error", "[client][clientapi]")
{
    point_at_refused_port();
    CHECK(idamClientAPI("", "HELP::help()", -1, 12345) < 0);
    CHECK(idamClientAPI("", "HELP::help()", 7, 12345) < 0);
    CHECK(idamClientAPI("/some/file.nc", "HELP::help()", -1, 0) < 0);
}

TEST_CASE("idamClientFileAPI reports a refused connection as an error", "[client][clientapi]")
{
    point_at_refused_port();
    CHECK(idamClientFileAPI("/some/file.nc", "HELP::help()", "") < 0);
    CHECK(idamClientFileAPI("/some/file.nc", "HELP::help()", "netcdf") < 0);
}
