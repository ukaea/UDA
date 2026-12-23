// How the server chooses the file format of a request: from an explicit FORMAT::path, from the name's extension (the
// plugin table first, then the built-in list), or from the default-format form. A name with no extension and no
// explicit format is refused: the server never opens the file to find out.

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <clientserver/initStructs.h>
#include <server/serverPlugin.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/udaDiagnostics.h>
#include <clientserver/udaStructs.h>
#include <plugins/pluginStructs.h>

namespace {

constexpr int NETCDF_REQUEST = REQUEST_READ_START;
constexpr int HDF5_REQUEST = REQUEST_READ_START + 1;
constexpr int IDA3_REQUEST = REQUEST_READ_START + 2;
constexpr int XML_REQUEST = REQUEST_READ_START + 3;
constexpr int CSV_REQUEST = REQUEST_READ_START + 4;
constexpr int TABLE_REQUEST = REQUEST_READ_START + 5;

struct Outcome {
    int error = 0;
    int request = 0;
    std::string format;
    std::string path;
    std::string file;
    std::string source;
    std::vector<std::string> messages;
};

int record_error(void* context, int, const char*, int, const char* message)
{
    static_cast<std::vector<std::string>*>(context)->emplace_back(message);
    return 0;
}

Outcome decode(const std::string& source)
{
    ENVIRONMENT environment{};
    std::strcpy(environment.api_delim, "::");
    std::strcpy(environment.api_format, "netcdf");

    PLUGIN_DATA plugins[6]{};
    const struct {
        const char* format;
        const char* extension;
        int request;
    } table[] = {{"netcdf", "", NETCDF_REQUEST}, {"hdf5", "", HDF5_REQUEST},   {"IDA3", "", IDA3_REQUEST},
                 {"xml", "", XML_REQUEST},       {"csv", "", CSV_REQUEST},     {"TABLEFMT", "tbl", TABLE_REQUEST}};
    for (int i = 0; i < 6; ++i) {
        std::strcpy(plugins[i].format, table[i].format);
        std::strcpy(plugins[i].extension, table[i].extension);
        plugins[i].request = table[i].request;
        plugins[i].plugin_class = UDA_PLUGIN_CLASS_FILE;
    }
    PLUGINLIST list{};
    list.count = 6;
    list.plugin = plugins;

    Outcome outcome;
    UDA_DIAGNOSTICS diag{};
    diag.error_function = record_error;
    diag.error_context = &outcome.messages;
    diag.log_level = 0;

    REQUEST_DATA request;
    initRequestData(&request);
    std::strcpy(request.signal, "test");
    std::strcpy(request.source, source.c_str());
    // The client sends the path it took from the source (the part after FORMAT:: if there is one)
    const auto delimiter = source.find("::");
    std::strcpy(request.path, source.substr(delimiter == std::string::npos ? 0 : delimiter + 2).c_str());
    outcome.error = udaMakeRequestData(&diag, &request, list, &environment);
    outcome.request = request.request;
    outcome.format = request.format;
    outcome.path = request.path;
    outcome.file = request.file;
    outcome.source = request.source;
    freeNameValueList(&request.nameValueList);
    return outcome;
}

const char* const NO_EXTENSION =
    "The file format cannot be determined from the name, which has no extension. "
    "Give the format explicitly, for example NETCDF::/path/to/file";

} // namespace

TEST_CASE("The built-in extensions choose the format")
{
    const struct {
        const char* source;
        const char* format;
        int request;
    } cases[] = {
        {"/data/run/file.nc", "netcdf", NETCDF_REQUEST}, {"/data/run/file.CDF", "netcdf", NETCDF_REQUEST},
        {"/data/run/file.hf", "hdf5", HDF5_REQUEST},     {"/data/run/file.h5", "hdf5", HDF5_REQUEST},
        {"/data/run/file.hdf5", "hdf5", HDF5_REQUEST},   {"/data/run/file.xml", "xml", XML_REQUEST},
        {"/data/run/file.csv", "csv", CSV_REQUEST},      {"/data/run/file.07", "IDA3", IDA3_REQUEST},
        {"/data/run/file.99", "IDA3", IDA3_REQUEST},
    };
    for (const auto& item : cases) {
        CAPTURE(item.source);
        const auto outcome = decode(item.source);
        REQUIRE(outcome.error == 0);
        CHECK(outcome.format == item.format);
        CHECK(outcome.request == item.request);
    }
}

TEST_CASE("An extension in the plugin table chooses the format")
{
    const auto outcome = decode("/data/run/file.tbl");
    REQUIRE(outcome.error == 0);
    CHECK(outcome.format == "TABLEFMT");
    CHECK(outcome.request == TABLE_REQUEST);
}

TEST_CASE("Only a two-digit numeric extension means IDA3")
{
    CHECK(decode("/data/run/file.123").error != 0);
    CHECK(decode("/data/run/file.7").error != 0);
}

TEST_CASE("An explicit format needs no extension")
{
    const auto outcome = decode("NETCDF::/data/run/file");
    REQUIRE(outcome.error == 0);
    CHECK(outcome.format == "netcdf");
    CHECK(outcome.request == NETCDF_REQUEST);
    CHECK(outcome.file == "file");
    CHECK(outcome.path == "/data/run/file");
}

TEST_CASE("The pulse and pass form chooses the default format")
{
    const auto outcome = decode("/99999/999");
    REQUIRE(outcome.error == 0);
    CHECK(outcome.format == "netcdf");
    CHECK(outcome.request == NETCDF_REQUEST);
}

TEST_CASE("An unknown extension is refused as before")
{
    const auto outcome = decode("/data/run/file.unknown");
    CHECK(outcome.error != 0);
    REQUIRE_FALSE(outcome.messages.empty());
    CHECK(outcome.messages.back() == "No File Format identified: Please specify.");
}

TEST_CASE("A name without an extension is refused with advice, not opened")
{
    for (const char* source : {"/data/run/file", "/data/run/file/", "relative_name"}) {
        CAPTURE(source);
        const auto outcome = decode(source);
        CHECK(outcome.error != 0);
        REQUIRE_FALSE(outcome.messages.empty());
        CHECK(outcome.messages.back() == NO_EXTENSION);
        // The message does not repeat what the client sent
        CHECK(outcome.messages.back().find("data/run") == std::string::npos);
    }
}

TEST_CASE("Server-side variables in the path are still expanded")
{
    REQUIRE(setenv("UDA_TEST_DATA_ROOT", "/srv/data", 1) == 0);

    const auto with_extension = decode("$UDA_TEST_DATA_ROOT/30420/my_data.nc");
    REQUIRE(with_extension.error == 0);
    CHECK(with_extension.format == "netcdf");
    CHECK(with_extension.file == "my_data.nc");
    CHECK(with_extension.path == "/srv/data/30420/my_data.nc");

    const auto explicit_format = decode("NETCDF::$UDA_TEST_DATA_ROOT/30420/my_data");
    REQUIRE(explicit_format.error == 0);
    CHECK(explicit_format.format == "netcdf");
    CHECK(explicit_format.file == "my_data");
    CHECK(explicit_format.path == "/srv/data/30420/my_data");

    // A variable in a name with no extension does not give it a format either
    const auto dotless = decode("$UDA_TEST_DATA_ROOT/30420/my_data");
    CHECK(dotless.error != 0);
    REQUIRE_FALSE(dotless.messages.empty());
    CHECK(dotless.messages.back() == NO_EXTENSION);

    REQUIRE(unsetenv("UDA_TEST_DATA_ROOT") == 0);
}
