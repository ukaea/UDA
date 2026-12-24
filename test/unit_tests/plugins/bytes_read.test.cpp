// catch includes
#include <catch2/catch_test_macros.hpp>

// std includes
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

// uda includes
#include <clientserver/udaStructs.h>
#include <clientserver/initStructs.h>
#include <clientserver/errorLog.h>
#include <clientserver/udaTypes.h>
#include <plugins/bytes/bytesPlugin.h>
#include <plugins/bytes/readBytesNonOptimally.h>

namespace fs = std::filesystem;

namespace {

constexpr int MiB = 1024 * 1024;

// Byte i of the test files is (i % 251): detects dropped, repeated or shifted chunks
char pattern(size_t i)
{
    return static_cast<char>(i % 251);
}

class TempFile
{
  public:
    explicit TempFile(size_t size)
    {
        std::string name = (fs::temp_directory_path() / "uda-bytes-read-XXXXXX").string();
        const int fd = mkstemp(name.data());    // unique across parallel runs
        REQUIRE(fd >= 0);
        close(fd);
        path = name;
        std::vector<char> content(size);
        for (size_t i = 0; i < size; ++i) {
            content[i] = pattern(i);
        }
        std::ofstream(path, std::ios::binary).write(content.data(), static_cast<std::streamsize>(size));
    }
    ~TempFile() { std::error_code ignored; fs::remove(path, ignored); }
    fs::path path;
};

struct Block
{
    DATA_BLOCK block;
    Block() { initDataBlock(&block); }
    ~Block()
    {
        free(block.data);
        free(block.dims);
    }
};

// Read size bytes of a pattern file with the given offset and limit and check the result
void check_read(size_t size, int offset, int max_bytes, size_t expected)
{
    TempFile file(size);
    FILE* fh = fopen(file.path.c_str(), "rb");
    REQUIRE(fh != nullptr);
    Block result;
    IDAM_PLUGIN_INTERFACE plugin_interface = {};
    REQUIRE(readBytes(&plugin_interface, fh, &result.block, offset, max_bytes, "", false) == 0);
    fclose(fh);
    REQUIRE(plugin_interface.error_stack.nerrors == 0);    // a successful read must not leave an error queued for the client
    REQUIRE(static_cast<size_t>(result.block.data_n) == expected);
    REQUIRE(result.block.dims[0].dim_n == result.block.data_n);
    for (size_t i = 0; i < expected; ++i) {
        if (result.block.data[i] != pattern(offset + i)) {
            FAIL("byte " << i << " differs");
        }
    }
}

} // namespace

TEST_CASE("readBytes reads files at and around the 1 MiB chunk boundary", "[BYTES]")
{
    for (int delta : {-1, 0, 1}) {
        SECTION("1 MiB " + std::to_string(delta)) {
            check_read(MiB + delta, 0, -1, MiB + delta);
        }
        SECTION("2 MiB " + std::to_string(delta)) {
            check_read(2 * MiB + delta, 0, -1, 2 * MiB + delta);
        }
    }
}

TEST_CASE("readBytes honours the byte-count limit", "[BYTES]")
{
    SECTION("limit below the file size") { check_read(3 * MiB, 0, 1000, 1000); }
    SECTION("limit on a chunk boundary") { check_read(3 * MiB, 0, MiB, MiB); }
    SECTION("limit past a chunk boundary") { check_read(3 * MiB, 0, MiB + 1, MiB + 1); }
    SECTION("limit equal to the file size") { check_read(MiB, 0, MiB, MiB); }
    SECTION("limit above the file size") { check_read(MiB, 0, 2 * MiB, MiB); }
    SECTION("offset and limit") { check_read(3 * MiB, MiB - 5, 10, 10); }
    SECTION("offset, no limit") { check_read(2 * MiB, MiB, -1, MiB); }
}

TEST_CASE("readBytes returns no data, without an error, for an empty file or an offset past the end", "[BYTES]")
{
    SECTION("empty file") { check_read(0, 0, -1, 0); }
    SECTION("empty file with a limit") { check_read(0, 0, 100, 0); }
    SECTION("offset past end of file") { check_read(100, 200, -1, 0); }
    SECTION("offset at end of file") { check_read(100, 100, -1, 0); }
}

TEST_CASE("readBytes distinguishes a read error from end of file", "[BYTES]")
{
    SECTION("a stream that cannot be read is an error") {
        TempFile file(16);
        FILE* fh = fopen(file.path.c_str(), "wb");    // write-only: fread fails with EBADF
        REQUIRE(fh != nullptr);
        Block result;
        IDAM_PLUGIN_INTERFACE plugin_interface = {};
        REQUIRE(readBytes(&plugin_interface, fh, &result.block, 0, -1, "", false) == 100008);
        fclose(fh);
        REQUIRE(plugin_interface.error_stack.nerrors > 0);
        REQUIRE(result.block.data == nullptr);
    }
    SECTION("end of file is not an error") {
        check_read(MiB, 0, -1, MiB);
    }
}

TEST_CASE("BYTES::size reports sizes that a 32-bit long cannot hold, and keeps the type of every other", "[BYTES]")
{
    struct Case { long long size; int type; };
    for (const Case expected : {Case{0, UDA_TYPE_LONG}, Case{1000, UDA_TYPE_LONG}, Case{INT32_MAX, UDA_TYPE_LONG},
                                Case{1LL << 31, UDA_TYPE_LONG64}, Case{1LL << 32, UDA_TYPE_LONG64},
                                Case{(5LL << 30) + 7, UDA_TYPE_LONG64}}) {
        INFO("size " << expected.size);
        TempFile file(0);
        REQUIRE(truncate(file.path.c_str(), expected.size) == 0);    // sparse: takes no disk space
        const std::string real_path = fs::canonical(file.path).string();
        setenv("UDA_DOWNLOADABLE_PATHS", fs::path(real_path).parent_path().c_str(), 1);

        char function[] = "size";
        char name[] = "path";
        std::string value = real_path;
        NAMEVALUE argument = {};
        argument.name = name;
        argument.value = value.data();
        REQUEST_DATA request = {};
        std::strcpy(request.function, function);
        request.nameValueList.pairCount = 1;
        request.nameValueList.nameValue = &argument;
        ENVIRONMENT environment = {};
        Block result;
        IDAM_PLUGIN_INTERFACE plugin_interface = {};
        plugin_interface.interfaceVersion = 1;
        plugin_interface.request_data = &request;
        plugin_interface.environment = &environment;
        plugin_interface.data_block = &result.block;
        REQUIRE(bytesPlugin(&plugin_interface) == 0);

        CHECK(result.block.data_type == expected.type);
        CHECK(result.block.rank == 0);
        CHECK(result.block.data_n == 1);
        if (result.block.data_type == UDA_TYPE_LONG64) {
            CHECK(*reinterpret_cast<long long*>(result.block.data) == expected.size);
        } else {
            CHECK(*reinterpret_cast<long*>(result.block.data) == expected.size);
        }
    }
}
