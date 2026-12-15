// A cache write is best effort: when it fails the request that was being cached has still succeeded, so the failure is
// logged and leaves nothing on the error stack, which the server and the client read as a failed request (uda-8xg.68).
#include <catch2/catch_test_macros.hpp>

#include <cache/fileCache.h>
#include <cache/memcache.hpp>
#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <cache/cache.h>
#include <cache/cacheGuard.hpp>
#include <clientserver/udaTypes.h>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <string>
#include <cstring>
#include <vector>

namespace {

struct Scalar {
    DATA_BLOCK block{};
    std::vector<double> data = std::vector<double>(200, 1.5);
    REQUEST_BLOCK request_block{};
    REQUEST_DATA request{};

    Scalar()
    {
        initDataBlock(&block);
        block.data_type = UDA_TYPE_DOUBLE;
        block.data_n = static_cast<int>(data.size());
        block.data = reinterpret_cast<char*>(data.data());
        block.rank = 0;
        initRequestData(&request);
        std::strcpy(request.signal, "TEST::CACHE_WRITE_FAILURE");
        request_block.num_requests = 1;
        request_block.requests = &request;
    }
};

// An error that is on the stack before the cache is used belongs to the request and must still be there, and be the only one
void record_request_error()
{
    initUdaErrorStack();
    addIdamError(UDA_CODE_ERROR_TYPE, "test", 42, "an error from the request");
}

void require_only_request_error()
{
    REQUIRE(udaNumErrors() == 1);
    UDA_ERROR_STACK errors;
    errors.nerrors = 0;
    concatUdaError(&errors);
    REQUIRE(errors.nerrors == 1);
    CHECK(errors.idamerror[0].code == 42);
    CHECK(std::string(errors.idamerror[0].msg) == "an error from the request");
}

} // namespace

TEST_CASE("A failed file cache write adds nothing to the error stack", "[cache]")
{
    // a cache directory that does not exist: the entry cannot be created
    setenv("UDA_CACHE_DIR", "/nonexistent-uda-cache-dir/for/test", 1);
    initUdaErrorStack();
    Scalar scalar;
    udaFileCacheWrite(&scalar.block, &scalar.request_block, nullptr, nullptr, 8, nullptr, 0, 0);
    CHECK(udaNumErrors() == 0);

    record_request_error();
    udaFileCacheWrite(&scalar.block, &scalar.request_block, nullptr, nullptr, 8, nullptr, 0, 0);
    require_only_request_error();
    unsetenv("UDA_CACHE_DIR");
}

TEST_CASE("A failed file cache read adds nothing to the error stack", "[cache]")
{
    setenv("UDA_CACHE_DIR", "/nonexistent-uda-cache-dir/for/test", 1);
    Scalar scalar;
    record_request_error();
    DATA_BLOCK* read = udaFileCacheRead(&scalar.request, nullptr, nullptr, 8, nullptr, 0, 0);
    CHECK(read == nullptr);
    require_only_request_error();
    unsetenv("UDA_CACHE_DIR");
}

// A corrupt or truncated entry is a miss: readCacheData never returns the part of the record it managed to decode
TEST_CASE("A truncated cache entry is a miss", "[cache]")
{
    Scalar scalar;
    FILE* full = std::tmpfile();
    REQUIRE(full != nullptr);
    writeCacheData(full, nullptr, nullptr, &scalar.block, 8, nullptr, 0, 0);
    std::fflush(full);
    const long size = std::ftell(full);
    REQUIRE(size > 200);

    std::rewind(full);
    std::vector<char> bytes(static_cast<size_t>(size));
    REQUIRE(std::fread(bytes.data(), 1, bytes.size(), full) == bytes.size());
    std::fclose(full);

    // the whole entry reads back
    {
        FILE* fp = std::tmpfile();
        std::fwrite(bytes.data(), 1, bytes.size(), fp);
        std::rewind(fp);
        DATA_BLOCK* read = readCacheData(fp, nullptr, nullptr, 8, nullptr, 0, 0);
        REQUIRE(read != nullptr);
        CHECK(read->data_n == 200);
        freeDataBlock(read);
        std::free(read);
        std::fclose(fp);
    }

    // cut anywhere before the end: nothing is returned
    for (size_t keep : {bytes.size() - 8, bytes.size() / 2, bytes.size() / 4, size_t{40}}) {
        INFO("kept " << keep << " of " << bytes.size() << " bytes");
        FILE* fp = std::tmpfile();
        std::fwrite(bytes.data(), 1, keep, fp);
        std::rewind(fp);
        initUdaErrorStack();
        DATA_BLOCK* read = readCacheData(fp, nullptr, nullptr, 8, nullptr, 0, 0);
        CHECK(read == nullptr);
        if (read != nullptr) {
            freeDataBlock(read);
            std::free(read);
        }
        std::fclose(fp);
    }
}

// A list that says it has three blocks but fails in the first: the other two must be freeable, not garbage
TEST_CASE("An entry that fails in its first of several blocks is a miss", "[cache]")
{
    Scalar scalar;
    FILE* full = std::tmpfile();
    REQUIRE(full != nullptr);
    writeCacheData(full, nullptr, nullptr, &scalar.block, 8, nullptr, 0, 0);
    std::fflush(full);
    std::rewind(full);
    std::vector<char> bytes(64);
    const size_t got = std::fread(bytes.data(), 1, bytes.size(), full);
    std::fclose(full);
    REQUIRE(got == bytes.size());

    // the list starts with its count as a big-endian int: make it 3, and keep little else
    bytes[0] = bytes[1] = bytes[2] = 0;
    bytes[3] = 3;
    for (size_t keep : {size_t{4}, size_t{12}, size_t{40}}) {
        INFO("kept " << keep << " bytes");
        FILE* fp = std::tmpfile();
        std::fwrite(bytes.data(), 1, keep, fp);
        std::rewind(fp);
        // leave garbage where the list's blocks will be allocated, so that a block never initialised is not freeable
        if (void* junk = std::malloc(3 * sizeof(DATA_BLOCK))) {
            std::memset(junk, 0xAB, 3 * sizeof(DATA_BLOCK));
            std::free(junk);
        }
        DATA_BLOCK* read = readCacheData(fp, nullptr, nullptr, 8, nullptr, 0, 0);
        CHECK(read == nullptr);
        std::fclose(fp);
    }
}

// The guard itself, which does not depend on what the file system lets this user do
TEST_CASE("CacheGuard removes only the errors added inside its scope", "[cache]")
{
    record_request_error();
    {
        uda::cache::CacheGuard guard("test action", uda::cache::CacheGuard::Use::WRITE);
        addIdamError(UDA_CODE_ERROR_TYPE, "test", 7, "an error from the cache");
        addIdamError(UDA_CODE_ERROR_TYPE, "test", 8, "another from the cache");
        REQUIRE(udaNumErrors() == 3);
    }
    require_only_request_error();

    {
        uda::cache::CacheGuard guard("test action", uda::cache::CacheGuard::Use::READ);   // nothing happens inside
    }
    require_only_request_error();

    initUdaErrorStack();
    {
        uda::cache::CacheGuard guard("test action", uda::cache::CacheGuard::Use::READ);
        addIdamError(UDA_CODE_ERROR_TYPE, "test", 7, "an error from the cache");
    }
    CHECK(udaNumErrors() == 0);
}

TEST_CASE("A truncated file cache entry is a miss and leaves the error stack alone", "[cache]")
{
    char dir[] = "/tmp/uda-cache-test-XXXXXX";
    REQUIRE(mkdtemp(dir) != nullptr);
    setenv("UDA_CACHE_DIR", dir, 1);
    setenv("UDA_CACHE_TABLE", "table", 1);

    Scalar scalar;
    initUdaErrorStack();
    REQUIRE(udaFileCacheWrite(&scalar.block, &scalar.request_block, nullptr, nullptr, 8, nullptr, 0, 0) == 0);

    std::string entry_file;
    if (DIR* d = opendir(dir)) {
        while (const dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (name.size() > 6 && name.compare(name.size() - 6, 6, ".cache") == 0) {
                entry_file = std::string(dir) + "/" + name;
            }
        }
        closedir(d);
    }
    REQUIRE(!entry_file.empty());
    struct stat st;
    REQUIRE(stat(entry_file.c_str(), &st) == 0);
    REQUIRE(truncate(entry_file.c_str(), st.st_size / 2) == 0);

    record_request_error();
    DATA_BLOCK* read = udaFileCacheRead(&scalar.request, nullptr, nullptr, 8, nullptr, 0, 0);
    CHECK(read == nullptr);
    require_only_request_error();

    unlink(entry_file.c_str());
    unlink((std::string(dir) + "/table").c_str());
    rmdir(dir);
    unsetenv("UDA_CACHE_DIR");
    unsetenv("UDA_CACHE_TABLE");
}

TEST_CASE("A cache entry that cannot be opened adds nothing to the error stack", "[cache]")
{
    if (geteuid() == 0) {
        SKIP("permissions do not stop root opening the entry");
    }
    char dir[] = "/tmp/uda-cache-test-XXXXXX";
    REQUIRE(mkdtemp(dir) != nullptr);
    setenv("UDA_CACHE_DIR", dir, 1);
    setenv("UDA_CACHE_TABLE", "table", 1);

    Scalar scalar;
    initUdaErrorStack();
    REQUIRE(udaFileCacheWrite(&scalar.block, &scalar.request_block, nullptr, nullptr, 8, nullptr, 0, 0) == 0);
    REQUIRE(udaNumErrors() == 0);

    // the table still lists the entry, but the file cannot be read
    std::string entry_file;
    if (DIR* d = opendir(dir)) {
        while (const dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (name.size() > 6 && name.compare(name.size() - 6, 6, ".cache") == 0) {
                entry_file = std::string(dir) + "/" + name;
            }
        }
        closedir(d);
    }
    REQUIRE(!entry_file.empty());
    REQUIRE(chmod(entry_file.c_str(), 0) == 0);

    record_request_error();
    DATA_BLOCK* read = udaFileCacheRead(&scalar.request, nullptr, nullptr, 8, nullptr, 0, 0);
    CHECK(read == nullptr);
    require_only_request_error();

    chmod(entry_file.c_str(), 0600);
    unlink(entry_file.c_str());
    unlink((std::string(dir) + "/table").c_str());
    rmdir(dir);
    unsetenv("UDA_CACHE_DIR");
    unsetenv("UDA_CACHE_TABLE");
}

#ifndef NOLIBMEMCACHED
TEST_CASE("A failed memcache write adds nothing to the error stack", "[cache]")
{
    // nothing listens on port 1: memcached_set fails
    setenv("UDA_CACHE_HOST", "127.0.0.1", 1);
    setenv("UDA_CACHE_PORT", "1", 1);
    initUdaErrorStack();
    Scalar scalar;
    auto* cache = uda::cache::open_cache();
    REQUIRE(cache != nullptr);
    ENVIRONMENT environment{};
    const int rc = uda::cache::cache_write(cache, &scalar.request, &scalar.block, nullptr, nullptr, environment, 8,
                                           CLIENTFLAG_CACHE, nullptr, 0, 0);
    CHECK(rc != 0);                     // the caller is told
    CHECK(udaNumErrors() == 0);         // but the request is not failed

    record_request_error();
    uda::cache::cache_write(cache, &scalar.request, &scalar.block, nullptr, nullptr, environment, 8, CLIENTFLAG_CACHE,
                            nullptr, 0, 0);
    require_only_request_error();

    record_request_error();
    CHECK(uda::cache::cache_read(cache, &scalar.request, nullptr, nullptr, environment, 8, CLIENTFLAG_CACHE, nullptr, 0,
                                 0) == nullptr);
    require_only_request_error();
    // (not free_cache(): it double frees the memcached handle that open_cache() copies, which is not part of this test)
}
#endif
