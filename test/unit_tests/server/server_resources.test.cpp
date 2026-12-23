#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <vector>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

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

#if defined(__linux__) || defined(__APPLE__)
size_t descriptor_count()
{
#ifdef __linux__
    const char* fd_dir = "/proc/self/fd";
#else
    const char* fd_dir = "/dev/fd";
#endif
    return std::distance(fs::directory_iterator(fd_dir), fs::directory_iterator{});
}

// Open descriptors above stderr that a child process would inherit.
size_t inheritable_descriptor_count()
{
#ifdef __linux__
    const char* fd_dir = "/proc/self/fd";
#else
    const char* fd_dir = "/dev/fd";
#endif
    std::vector<int> fds;
    for (const auto& entry : fs::directory_iterator(fd_dir)) {
        fds.push_back(std::atoi(entry.path().filename().c_str()));
    }
    size_t count = 0;
    for (int fd : fds) {
        const int flags = fcntl(fd, F_GETFD);
        if (fd > 2 && flags >= 0 && (flags & FD_CLOEXEC) == 0) ++count;
    }
    return count;
}
#endif

// Sets an environment variable for the lifetime of the object, then restores its previous state.
class EnvironmentVariable {
public:
    EnvironmentVariable(const char* name, const char* value) : name_(name)
    {
        if (const char* old = std::getenv(name)) {
            old_ = old;
            had_old_ = true;
        }
        REQUIRE(setenv(name, value, 1) == 0);
    }
    ~EnvironmentVariable()
    {
        if (had_old_) {
            setenv(name_.c_str(), old_.c_str(), 1);
        } else {
            unsetenv(name_.c_str());
        }
    }
    EnvironmentVariable(const EnvironmentVariable&) = delete;
    EnvironmentVariable& operator=(const EnvironmentVariable&) = delete;

private:
    std::string name_;
    std::string old_;
    bool had_old_ = false;
};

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

TEST_CASE("Server record streams open once, close idempotently and refuse a second open")
{
    IoData io_data{};
    ServerXdrStreams streams;
    streams.close();

    REQUIRE(streams.open(&io_data));
    CHECK(streams.input()->x_op == XDR_DECODE);
    CHECK(streams.output()->x_op == XDR_ENCODE);
    CHECK_FALSE(streams.open(&io_data));
    streams.close();
    streams.close();
    CHECK(streams.input()->x_ops == nullptr);
    CHECK(streams.output()->x_ops == nullptr);
}

TEST_CASE("The plugin registry grows while preserving registration order")
{
    TestDirectory directory;
    const auto config = directory.path / "plugins.conf";
    EnvironmentVariable plugin_config("UDA_PLUGIN_CONFIG", config.c_str());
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

#if defined(__linux__) || defined(__APPLE__)
    const auto before = descriptor_count();
#endif
    for (int i = 0; i < 10; ++i) {
        REQUIRE(decode_source(missing) == -1);
        REQUIRE(decode_source(unknown) == -1);
    }
#if defined(__linux__) || defined(__APPLE__)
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
#if defined(__linux__) || defined(__APPLE__)
    const auto before = descriptor_count();
#endif
    {
        uda::PluginOutputCapture capture;
        REQUIRE(capture.status() != 0);
    }
    REQUIRE_FALSE(redirect.is_capturing());
    closeUdaError();
#if defined(__linux__) || defined(__APPLE__)
    REQUIRE(descriptor_count() == before);
#endif

    REQUIRE(setenv("UDA_PLUGIN_REDIRECT_FILE", fixed.c_str(), 1) == 0);
    try {
        const auto inheritable_before = inheritable_descriptor_count();
        uda::PluginOutputCapture capture;
        REQUIRE(capture.status() == 0);
        // The saved stdout/stderr copies and the redirect file must not leak into plugin children.
        REQUIRE(inheritable_descriptor_count() == inheritable_before);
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
        const auto inheritable_before = inheritable_descriptor_count();
        uda::PluginOutputCapture capture;
        REQUIRE(capture.status() == 0);
        // The temporary redirect file has no name once opened (on POSIX), so a session that ends without closing it
        // leaves nothing behind: only the fixed file made earlier is in the directory while capturing.
        REQUIRE(std::distance(fs::directory_iterator(directory.path), fs::directory_iterator{}) == 1);
        for (const auto& entry : fs::directory_iterator(directory.path)) {
            REQUIRE(entry.path().filename().string().rfind("idamPLUGIN", 0) == std::string::npos);
        }
        // Same for the mkstemp temporary redirect file (inherited by popen children otherwise).
        REQUIRE(inheritable_descriptor_count() == inheritable_before);
    }
    REQUIRE(redirect.close() == 0);
    REQUIRE(redirect.close() == 0);
    REQUIRE(std::distance(fs::directory_iterator(directory.path), fs::directory_iterator{}) == 1);
    REQUIRE(fs::is_regular_file(fixed));
#if defined(__linux__) || defined(__APPLE__)
    REQUIRE(descriptor_count() == before);
#endif
}

#if defined(__linux__) || defined(__APPLE__)
TEST_CASE("A session ended by _exit while capturing plugin output leaves no temporary file")
{
    TestDirectory directory;
    REQUIRE(unsetenv("UDA_PLUGIN_REDIRECT_FILE") == 0);
    REQUIRE(setenv("UDA_PLUGIN_REDIRECT_DIR", directory.path.c_str(), 1) == 0);

    const pid_t child = fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        // As abort_session does: no destructors, no close()
        uda::PluginOutputCapture capture;
        if (capture.status() != 0) _exit(2);
        std::fputs("plugin output\n", stdout);
        _exit(151);
    }
    int status = 0;
    REQUIRE(waitpid(child, &status, 0) == child);
    REQUIRE(WIFEXITED(status));
    REQUIRE(WEXITSTATUS(status) == 151);
    REQUIRE(std::distance(fs::directory_iterator(directory.path), fs::directory_iterator{}) == 0);
    REQUIRE(unsetenv("UDA_PLUGIN_REDIRECT_DIR") == 0);
}
#endif
