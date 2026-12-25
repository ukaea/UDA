// A request that comes without a delimiter is read with the server's (UDA_API_DELIM), or with "::" if the server has none.
// The server reads its environment once: a process for each case.
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include <clientserver/initStructs.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/udaDiagnostics.h>
#include <clientserver/udaErrors.h>
#include <plugins/pluginStructs.h>
#include <server/getServerEnvironment.h>

namespace {

constexpr int LIBRARY_REQUEST = 1000;

struct Parsed {
    std::unique_ptr<REQUEST_DATA> request{new REQUEST_DATA()};
    int error = 0;

    Parsed(const std::string& signal, const std::string& source, const std::string& delimiter)
    {
        PLUGIN_DATA library = {};
        std::strcpy(library.format, "LIB");
        library.plugin_class = UDA_PLUGIN_CLASS_FUNCTION;
        library.request = LIBRARY_REQUEST;
        PLUGINLIST plugins = {};
        plugins.count = 1;
        plugins.mcount = 1;
        plugins.plugin = &library;

        UDA_ERROR_STACK errors = {};
        UDA_DIAGNOSTICS diag = {};
        diag.error_function = udaErrorStackSink;
        diag.error_context = &errors;

        initRequestData(request.get());
        std::strcpy(request->signal, signal.c_str());
        std::strcpy(request->source, source.c_str());
        std::strcpy(request->api_delim, delimiter.c_str());
        error = udaMakeRequestData(&diag, request.get(), plugins, getServerEnvironment());
    }

    ~Parsed() { freeNameValueList(&request->nameValueList); }
};

void check_library_call(const Parsed& parsed)
{
    CHECK(parsed.error == 0);
    CHECK(parsed.request->request == LIBRARY_REQUEST);
    CHECK(std::string(parsed.request->format) == "LIB");
    CHECK(std::string(parsed.request->function) == "name");
    CHECK(parsed.request->nameValueList.pairCount == 1);
}

// `delimiter` is the one that the server is expected to use for a request that has none
void check_requests(const std::string& delimiter)
{
    check_library_call(Parsed("LIB" + delimiter + "name(value=1)", "", ""));
    check_library_call(Parsed("", "LIB" + delimiter + "name(value=1)", ""));

    // The delimiter of a request goes before the server's
    check_library_call(Parsed("LIB%%name(value=1)", "", "%%"));
}

} // namespace

TEST_CASE("The server has no delimiter", "[unset]")
{
    unsetenv("UDA_API_DELIM");
    check_requests("::");
}

TEST_CASE("The server has a delimiter", "[set]")
{
    setenv("UDA_API_DELIM", "|", 1);
    check_requests("|");
}
