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

    REQUEST_DATA request{};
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

namespace {

constexpr int XV_REQUEST = REQUEST_READ_START + 6;

struct OwnRequest {
    int error = 0;
    int request = 0;
    int exp_number = 0;
    int pass = 0;
    std::string device;
    std::string archive;
    std::string signal;
    std::string source;
    std::string function;
};

// "::" in the arguments stands for the delimiter of the client, unless translate is false. An empty delimiter is not set
OwnRequest decode_own(std::string signal, std::string source, const std::string& server_delimiter,
                      const std::string& client_delimiter, const char* own_device = "HERE", const char* own_archive = "ARCH",
                      bool translate = true)
{
    const std::string used = !client_delimiter.empty() ? client_delimiter : !server_delimiter.empty() ? server_delimiter : "::";
    for (std::string* text : {&signal, &source}) {
        for (size_t at = 0; translate && (at = text->find("::", at)) != std::string::npos; at += used.size()) {
            text->replace(at, 2, used);
        }
    }

    ENVIRONMENT environment{};
    std::strcpy(environment.api_device, own_device);
    std::strcpy(environment.api_archive, own_archive);
    std::strcpy(environment.api_delim, server_delimiter.c_str());

    PLUGIN_DATA plugins[2]{};
    std::strcpy(plugins[0].format, "XV");
    plugins[0].request = XV_REQUEST;
    plugins[0].plugin_class = UDA_PLUGIN_CLASS_FUNCTION;
    std::strcpy(plugins[1].format, "netcdf");
    plugins[1].request = NETCDF_REQUEST;
    plugins[1].plugin_class = UDA_PLUGIN_CLASS_FILE;
    PLUGINLIST list{};
    list.count = 2;
    list.plugin = plugins;

    UDA_DIAGNOSTICS diag{};
    std::vector<std::string> messages;
    diag.error_function = record_error;
    diag.error_context = &messages;

    REQUEST_DATA request;
    initRequestData(&request);
    std::strcpy(request.api_delim, client_delimiter.c_str());
    std::strcpy(request.signal, signal.c_str());
    std::strcpy(request.source, source.c_str());
    OwnRequest outcome;
    outcome.error = udaMakeRequestData(&diag, &request, list, &environment);
    outcome.request = request.request;
    outcome.exp_number = request.exp_number;
    outcome.pass = request.pass;
    outcome.device = request.device_name;
    outcome.archive = request.archive;
    outcome.signal = request.signal;
    outcome.source = request.source;
    outcome.function = request.function;
    freeNameValueList(&request.nameValueList);
    return outcome;
}

} // namespace

TEST_CASE("The server knows its own device and archive, whether it has a delimiter or not")
{
    for (const char* server : {"", "::", "|"}) {
        for (const char* client : {"", *server ? server : "::"}) {
            CAPTURE(server, client);
            const auto decode = [&](const char* signal, const char* source) {
                return decode_own(signal, source, server, client);
            };

            for (const char* source : {"HERE::12345/7", "here::12345/7", "12345/7"}) {
                CAPTURE(source);
                const auto outcome = decode("signal", source);
                CHECK(outcome.error == 0);
                CHECK(outcome.request == REQUEST_READ_GENERIC);
                CHECK(outcome.device == "HERE");
                CHECK(outcome.exp_number == 12345);
                CHECK(outcome.pass == 7);
            }

            const auto function = decode("", "HERE::XV::seen()");
            CHECK(function.error == 0);
            CHECK(function.request == XV_REQUEST);
            CHECK(function.function == "seen");

            for (const char* source : {"HERE", "here", "", "HERE::"}) {
                CAPTURE(source);
                const auto device_only = decode("XV::seen()", source);
                CHECK(device_only.error == 0);
                CHECK(device_only.request == XV_REQUEST);
                CHECK(device_only.device == "HERE");
                CHECK(device_only.function == "seen");
            }

            const auto other = decode("signal", "THERE::12345");
            CHECK(other.error == 0);
            CHECK(other.device == "THERE");
            CHECK(other.source == (std::string("THERE") + (*client ? client : *server ? server : "::") + "12345"));

            const auto archive = decode("ARCH::signal", "HERE::12345");
            CHECK(archive.error == 0);
            CHECK(archive.signal == "signal");
            CHECK(archive.archive == "ARCH");
            CHECK(archive.exp_number == 12345);

            const auto in_archive = decode("ARCH::XV::seen()", "");
            CHECK(in_archive.error == 0);
            CHECK(in_archive.request == XV_REQUEST);

            CHECK(decode("ARCH::", "").error != 0);    // neither a signal nor a source
            CHECK(decode("ARCH::", "HERE::").error != 0);

            // Only the name with a delimiter is the server's own device
            for (const char* source : {"HEREABOUTS.nc", "heretic.nc"}) {
                const auto file = decode("signal", source);
                CHECK(file.error == 0);
                CHECK(file.source == source);
            }
            // Nor is the archive's name alone more than a signal
            const auto signal = decode("ARCH", "");
            CHECK(signal.error == 0);
            CHECK(signal.signal == "ARCH");
            const auto longer = decode("signal", "HEREFORD::12345");
            CHECK(longer.error == 0);
            CHECK(longer.device == "HEREFORD");
            CHECK(decode("signal", "HERE12345").error != 0);
        }
    }
}

TEST_CASE("The server knows its own device by its own delimiter too, when the client has another")
{
    for (const char* server : {"", "::", "|"}) {
        for (const char* client : {"", "::", "|"}) {
            CAPTURE(server, client);
            const std::string own = std::string("HERE") + (*server ? server : "::");
            const auto number = decode_own("signal", own + "12345/7", server, client, "HERE", "ARCH", false);
            CHECK(number.error == 0);
            CHECK(number.device == "HERE");
            CHECK(number.exp_number == 12345);
            CHECK(number.pass == 7);
            const auto function = decode_own("signal", own + "name(value=1)", server, client, "HERE", "ARCH", false);
            CHECK(function.error == 0);
            CHECK(function.function == "name");
        }
    }
}

TEST_CASE("A client's delimiter that is not the server's separates the device from a number, but does not end it")
{
    for (const char* server : {"", "::"}) {
        CAPTURE(server);
        const auto number = decode_own("signal", "HERE::12345/7", server, "|");
        CHECK(number.error == 0);
        CHECK(number.device == "HERE");
        CHECK(number.exp_number == 12345);
        CHECK(number.pass == 7);
        CHECK(decode_own("XV::seen()", "HERE::", server, "|").error != 0);
    }
}

TEST_CASE("A server without a device or an archive of its own reads requests as before")
{
    for (const char* server : {"", "::"}) {
        for (const char* client : {"", "::", "|"}) {
            CAPTURE(server, client);
            const auto decode = [&](const char* signal, const char* source) {
                return decode_own(signal, source, server, client, "", "");
            };
            const auto number = decode("signal", "12345/7");
            CHECK(number.error == 0);
            CHECK(number.device.empty());
            CHECK(number.exp_number == 12345);
            CHECK(number.pass == 7);

            const auto other = decode("signal", "THERE::12345");
            CHECK(other.error == 0);
            CHECK(other.device == "THERE");

            const auto function = decode("XV::seen()", "");
            CHECK(function.error == 0);
            CHECK(function.request == XV_REQUEST);
            CHECK(function.function == "seen");
        }
    }
}
