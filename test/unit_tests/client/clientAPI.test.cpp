// idamClientAPI() and idamClientFileAPI() (the entry points of the Fortran and IDL wrappers) build their request from a
// source string held in a char array. They must hand it to the request builder as a string, not read its bytes as a pointer.
// No server is needed: the call fails to connect, and must say so rather than crash.
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>

#include <clientserver/udaErrors.h>

#include <client/accAPI.h>
#include <client/clientAPI.h>
#include <client/udaGetAPI.h>
#include <client/udaPutAPI.h>

namespace {

// Nothing listens on port 1 of the loopback interface. A refused connection is retried after a random delay of up to
// UDA_MAX_SOCKET_DELAY seconds (default 10, which the client reads when it first connects): every failed call would take
// about 20 seconds, so the tests ask for no delay. The retries themselves still happen.
void point_at_refused_port()
{
#ifdef _WIN32
    _putenv_s("UDA_MAX_SOCKET_DELAY", "0");
#else
    setenv("UDA_MAX_SOCKET_DELAY", "0", 1);
#endif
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

// The source string is held in a STRING_LENGTH + 1 buffer and the request builder accepts at most STRING_LENGTH - 1
// characters. A longer file name is an argument error (not truncated, not copied past the buffer): the call fails before
// any connection is attempted, so it reports SOURCE_ARG_TOO_LONG rather than a connection error.
TEST_CASE("idamClientAPI rejects an over-long file name", "[client][clientapi]")
{
    point_at_refused_port();
    CHECK(idamClientAPI(std::string(1024, 'a').c_str(), "HELP::help()", -1, 0) == -SOURCE_ARG_TOO_LONG);
    CHECK(idamClientAPI(std::string(5000, 'a').c_str(), "HELP::help()", -1, 0) == -SOURCE_ARG_TOO_LONG);
}

TEST_CASE("idamClientAPI accepts the longest file name", "[client][clientapi]")
{
    point_at_refused_port();
    int rc = idamClientAPI(std::string(1023, 'a').c_str(), "HELP::help()", -1, 0);
    CHECK(rc < 0);
    CHECK(rc != -SOURCE_ARG_TOO_LONG); // got as far as connecting
}

TEST_CASE("idamClientFileAPI rejects an over-long file name", "[client][clientapi]")
{
    point_at_refused_port();
    CHECK(idamClientFileAPI(std::string(1024, 'a').c_str(), "HELP::help()", "") == -SOURCE_ARG_TOO_LONG);
    CHECK(idamClientFileAPI(std::string(5000, 'a').c_str(), "HELP::help()", "") == -SOURCE_ARG_TOO_LONG);
    // format and file together are over the limit: no silent truncation of the path
    CHECK(idamClientFileAPI(std::string(1020, 'a').c_str(), "HELP::help()", "netcdf") == -SOURCE_ARG_TOO_LONG);
    CHECK(idamClientFileAPI(std::string(1000, 'a').c_str(), "HELP::help()", std::string(2000, 'f').c_str()) ==
          -SOURCE_ARG_TOO_LONG);
}

TEST_CASE("idamClientFileAPI accepts the longest file name", "[client][clientapi]")
{
    point_at_refused_port();
    int rc = idamClientFileAPI(std::string(1023, 'a').c_str(), "HELP::help()", "");
    CHECK(rc < 0);
    CHECK(rc != -SOURCE_ARG_TOO_LONG);
    // "netcdf::" is 8 characters
    rc = idamClientFileAPI(std::string(1015, 'a').c_str(), "HELP::help()", "netcdf");
    CHECK(rc < 0);
    CHECK(rc != -SOURCE_ARG_TOO_LONG);
}

TEST_CASE("idamClientAPI and idamClientFileAPI reject an over-long signal", "[client][clientapi]")
{
    point_at_refused_port();
    // makeClientRequestBlock() reports this as its own error code; it is the request builder's length check that matters
    CHECK(idamClientAPI("", std::string(5000, 's').c_str(), -1, 12345) < 0);
    CHECK(idamClientFileAPI("/some/file.nc", std::string(5000, 's').c_str(), "") < 0);
}

namespace {

// Leaves another call's error behind, where the accessors look for the error of a call that returned no handle
void fail_differently()
{
    const char* signal = "HELP::help()";
    const char* source = "";
    int handle = 0;
    REQUIRE(idamGetBatchAPI(&signal, &source, -1, &handle) == -UDA_INVALID_BATCH_ARGUMENT);
    REQUIRE(getIdamErrorCode(-1) == UDA_INVALID_BATCH_ARGUMENT);
}

void check_reported(int rc, int code, const std::string& text)
{
    CHECK(rc == -code);
    CHECK(getIdamErrorCode(rc) == code);
    CHECK(std::string(getIdamErrorMsg(rc)).find(text) != std::string::npos);
}

} // namespace

// The request is refused by the client's own checks: the accessors must report that, not the error of the last reply
TEST_CASE("a get that fails before anything is sent reports its own error", "[client][clientapi]")
{
    const std::string long_signal(20000, 's');
    const std::string long_source(5000, 'a');
    const std::string signal_text = "Signal/Data Object Argument string is too long";
    const std::string source_text = "Data Source Argument string is too long";

    SECTION("idamGetAPI") {
        fail_differently();
        check_reported(idamGetAPI("HELP::help()", long_source.c_str()), SOURCE_ARG_TOO_LONG, source_text);
        check_reported(idamGetAPI(long_signal.c_str(), ""), SIGNAL_ARG_TOO_LONG, signal_text);
    }

    SECTION("idamClientAPI") {
        fail_differently();
        check_reported(idamClientAPI(long_source.c_str(), "HELP::help()", -1, 0), SOURCE_ARG_TOO_LONG, source_text);
        check_reported(idamClientAPI("", long_signal.c_str(), -1, 12345), SIGNAL_ARG_TOO_LONG, signal_text);
        check_reported(idamClientAPI(long_source.c_str(), "HELP::help()", -1, 0), SOURCE_ARG_TOO_LONG, source_text);
    }

    SECTION("idamClientFileAPI") {
        fail_differently();
        check_reported(idamClientFileAPI(long_source.c_str(), "HELP::help()", ""), SOURCE_ARG_TOO_LONG, source_text);
        check_reported(idamClientFileAPI("/some/file.nc", long_signal.c_str(), ""), SIGNAL_ARG_TOO_LONG, signal_text);
        check_reported(idamClientFileAPI(long_source.c_str(), "HELP::help()", "netcdf"), SOURCE_ARG_TOO_LONG, source_text);
    }
}

TEST_CASE("a put that fails before anything is sent reports its own error", "[client][clientapi]")
{
    const std::string long_instruction(20000, 's');
    const std::string text = "Signal/Data Object Argument string is too long";

    fail_differently();
    check_reported(idamPutAPI(long_instruction.c_str(), nullptr), SIGNAL_ARG_TOO_LONG, text);
    fail_differently();
    check_reported(idamPutListAPI(long_instruction.c_str(), nullptr), SIGNAL_ARG_TOO_LONG, text);
}
