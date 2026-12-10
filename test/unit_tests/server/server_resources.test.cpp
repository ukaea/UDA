#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>

#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/makeRequestBlock.h>
#include <server/createXDRStream.h>
#include <server/initPluginList.h>
#include <server/pluginStreamRedirect.hpp>
#include <server/serverPlugin.h>
#include <structures/struct.h>

namespace {

namespace fs = std::filesystem;

struct TestDirectory {
    TestDirectory()
    {
        char name[] = "/tmp/uda-resources-XXXXXX";
        const char* dir = mkdtemp(name);
        REQUIRE(dir != nullptr);
        path = dir;
    }

    ~TestDirectory()
    {
        std::error_code error;
        fs::remove_all(path, error);
    }

    fs::path path;
};

int decode_source(const fs::path& path)
{
    ENVIRONMENT environment{};
    std::strcpy(environment.api_delim, "::");

    PLUGIN_DATA plugins[3]{};
    std::strcpy(plugins[0].format, "netcdf");
    std::strcpy(plugins[1].format, "hdf5");
    std::strcpy(plugins[2].format, "IDA3");
    for (int i = 0; i < 3; ++i) {
        plugins[i].request = REQUEST_READ_START + i;
        plugins[i].plugin_class = UDA_PLUGIN_CLASS_FILE;
    }
    PLUGINLIST list{};
    list.count = 3;
    list.plugin = plugins;

    REQUEST_DATA request;
    initRequestData(&request);
    std::strcpy(request.signal, "test");
    std::strcpy(request.source, path.c_str());
    const int error = makeRequestData(&request, list, &environment);
    freeNameValueList(&request.nameValueList);
    closeUdaError();
    return error == 0 ? request.request : -1;
}

#ifdef __linux__
size_t descriptor_count()
{
    return std::distance(fs::directory_iterator("/proc/self/fd"), fs::directory_iterator{});
}
#endif

} // namespace

TEST_CASE("Encoding compound fields preserves their shape")
{
    for (int rank : {1, 2}) {
        CAPTURE(rank);
        int shape[] = {3, 2};
        COMPOUNDFIELD source{};
        source.rank = rank;
        source.count = rank == 1 ? shape[0] : shape[0] * shape[1];
        source.shape = shape;

        char wire[1024]{};
        XDR stream{};
        xdrmem_create(&stream, wire, sizeof(wire), XDR_ENCODE);
        const bool encoded = xdr_compoundfield(&stream, &source);
        const auto size = xdr_getpos(&stream);
        xdr_destroy(&stream);
        REQUIRE(encoded);
        CHECK(source.shape == shape);

        COMPOUNDFIELD decoded{};
        xdrmem_create(&stream, wire, size, XDR_DECODE);
        const bool received = xdr_compoundfield(&stream, &decoded);
        const auto consumed = xdr_getpos(&stream);
        xdr_destroy(&stream);
        CHECK(received);
        CHECK(consumed == size);
        CHECK(decoded.rank == rank);
        CHECK(decoded.count == source.count);
        CHECK((decoded.shape == nullptr) == (rank == 1));
        if (rank == 2 && decoded.shape != nullptr) {
            CHECK(decoded.shape[0] == shape[0]);
            CHECK(decoded.shape[1] == shape[1]);
        }
        freeCompoundField(&decoded);
    }
}

TEST_CASE("Server record streams can be reopened and closed safely")
{
    IoData io_data{};
    ServerXdrStreams streams;
    streams.close();

    for (int i = 0; i < 2; ++i) {
        REQUIRE(streams.open(&io_data));
        CHECK(streams.input()->x_op == XDR_DECODE);
        CHECK(streams.output()->x_op == XDR_ENCODE);
        streams.close();
        CHECK(streams.input()->x_ops == nullptr);
        CHECK(streams.output()->x_ops == nullptr);
    }
}

TEST_CASE("The plugin registry grows while preserving registration order")
{
    TestDirectory directory;
    const auto config = directory.path / "plugins.conf";
    REQUIRE(setenv("UDA_PLUGIN_CONFIG", config.c_str(), 1) == 0);
    ENVIRONMENT environment{};

    for (int count : {0, 2, 105}) {
        CAPTURE(count);
        {
            std::ofstream file(config);
            REQUIRE(file.is_open());
            for (int i = 0; i < count; ++i) {
                file << "DEVICE" << i << ",device,UDA,localhost,56565,1,0,1,Test device,example\n";
            }
        }

        PLUGINLIST list{};
        std::unique_ptr<PLUGINLIST, decltype(&freePluginList)> cleanup{&list, freePluginList};
        initPluginList(&list, &environment);
        REQUIRE(list.count == count + 4);
        CHECK(list.mcount >= list.count);
        if (count <= 2) {
            CHECK(list.mcount < REQUEST_PLUGIN_MCOUNT);
        }
        CHECK(std::string(list.plugin[0].format) == "GENERIC");
        CHECK(std::string(list.plugin[1].format) == "SERVERSIDE");
        CHECK(std::string(list.plugin[2].format) == "SSIDE");
        CHECK(std::string(list.plugin[3].format) == "SS");
        for (int i = 0; i < count; ++i) {
            CHECK(std::string(list.plugin[i + 4].format) == "DEVICE" + std::to_string(i));
        }
    }
    REQUIRE(unsetenv("UDA_PLUGIN_CONFIG") == 0);
}

TEST_CASE("Extensionless source probes release their command pipes")
{
    TestDirectory directory;
    const auto netcdf = directory.path / "classic";
    const auto hdf = directory.path / "container";
    const auto unknown = directory.path / "unknown";
    const auto missing = directory.path / "missing";
    std::ofstream(netcdf, std::ios::binary).write("CDF\x01\0", 5);
    std::ofstream(hdf, std::ios::binary).write("\x89HDF\r\n\x1a\n", 8);
    std::ofstream(unknown) << "unknown\n";

    REQUIRE(setenv("UDA_DUMP_IDA", "", 1) == 0);
    REQUIRE(unsetenv("UDA_DUMP_NETCDF") == 0);
    REQUIRE(decode_source(netcdf) == REQUEST_READ_START);
    REQUIRE(decode_source(hdf) == -1);
    REQUIRE(setenv("UDA_DUMP_NETCDF", "", 1) == 0);
    REQUIRE(decode_source(hdf) == -1);
    REQUIRE(setenv("UDA_DUMP_NETCDF", "printf 'netcdf example'", 1) == 0);
    REQUIRE(decode_source(hdf) == REQUEST_READ_START);
    REQUIRE(setenv("UDA_DUMP_NETCDF", "true", 1) == 0);
    REQUIRE(decode_source(hdf) == REQUEST_READ_START + 1);

    REQUIRE(setenv("UDA_DUMP_IDA", "printf 'one\\ntwo\\nthree\\nfour\\nopened\\n'", 1) == 0);
    REQUIRE(decode_source(unknown) == REQUEST_READ_START + 2);
    REQUIRE(setenv("UDA_DUMP_IDA", "printf 'one\\ntwo\\n'", 1) == 0);
    REQUIRE(decode_source(unknown) == -1);
    REQUIRE(setenv("UDA_DUMP_IDA", "true", 1) == 0);

#ifdef __linux__
    const auto before = descriptor_count();
#endif
    for (int i = 0; i < 10; ++i) {
        REQUIRE(decode_source(missing) == -1);
        REQUIRE(decode_source(unknown) == -1);
    }
#ifdef __linux__
    REQUIRE(descriptor_count() == before);
#endif
}

TEST_CASE("Plugin redirection restores streams and only removes its own temporary file")
{
    TestDirectory directory;
    const auto fixed = directory.path / "fixed";

    // Exercise the exported fallback as well as the session owner.
    REQUIRE(udaServerRedirectStdStreams(false, true) == 0);
    REQUIRE(setenv("UDA_PLUGIN_REDIRECT_FILE", fixed.c_str(), 1) == 0);
    REQUIRE(udaServerRedirectStdStreams(false) == 0);
    std::fputs("standalone stdout\n", stdout);
    REQUIRE(udaServerRedirectStdStreams(true) == 0);
    REQUIRE(udaServerRedirectStdStreams(false, true) == 0);
    REQUIRE(fs::is_regular_file(fixed));

    uda::PluginStreamRedirect redirect;
    redirect.activate();
    REQUIRE(redirect.close() == 0);
    REQUIRE(setenv("UDA_PLUGIN_REDIRECT_FILE", (directory.path / "missing/file").c_str(), 1) == 0);
#ifdef __linux__
    const auto before = descriptor_count();
#endif
    {
        uda::PluginOutputCapture capture;
        REQUIRE(capture.status() != 0);
    }
    REQUIRE_FALSE(redirect.is_capturing());
    closeUdaError();
#ifdef __linux__
    REQUIRE(descriptor_count() == before);
#endif

    REQUIRE(setenv("UDA_PLUGIN_REDIRECT_FILE", fixed.c_str(), 1) == 0);
    try {
        uda::PluginOutputCapture capture;
        REQUIRE(capture.status() == 0);
        {
            uda::PluginOutputCapture nested;
            REQUIRE(nested.status() == 0);
            std::fputs("nested stderr\n", stderr);
        }
        std::fputs("plugin stdout\n", stdout);
        throw -1;
    } catch (int plugin_error) {
        REQUIRE(plugin_error == -1);
    }
    REQUIRE_FALSE(redirect.is_capturing());
    REQUIRE(redirect.close() == 0);
    {
        std::ifstream file(fixed);
        const std::string contents(std::istreambuf_iterator<char>{file}, {});
        REQUIRE(contents.find("nested stderr\n") != std::string::npos);
        REQUIRE(contents.find("plugin stdout\n") != std::string::npos);
    }

    REQUIRE(unsetenv("UDA_PLUGIN_REDIRECT_FILE") == 0);
    REQUIRE(setenv("UDA_PLUGIN_REDIRECT_DIR", directory.path.c_str(), 1) == 0);
    {
        uda::PluginOutputCapture capture;
        REQUIRE(capture.status() == 0);
        REQUIRE(std::distance(fs::directory_iterator(directory.path), fs::directory_iterator{}) == 2);
    }
    REQUIRE(redirect.close() == 0);
    REQUIRE(redirect.close() == 0);
    REQUIRE(std::distance(fs::directory_iterator(directory.path), fs::directory_iterator{}) == 1);
    REQUIRE(fs::is_regular_file(fixed));
#ifdef __linux__
    REQUIRE(descriptor_count() == before);
#endif
}
