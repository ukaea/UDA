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
