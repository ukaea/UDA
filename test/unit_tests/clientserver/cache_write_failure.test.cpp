// A cache write is best effort: when it fails the request that was being cached has still succeeded, so the failure is
// logged and leaves nothing on the error stack, which the server and the client read as a failed request (uda-8xg.68).
#include <catch2/catch_test_macros.hpp>

#include <cache/fileCache.h>
#include <cache/memcache.hpp>
#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaTypes.h>

#include <cstdlib>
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

} // namespace

TEST_CASE("A failed file cache write adds nothing to the error stack", "[cache]")
{
    // a cache directory that does not exist: the entry cannot be created
    setenv("UDA_CACHE_DIR", "/nonexistent-uda-cache-dir/for/test", 1);
    initUdaErrorStack();
    Scalar scalar;
    udaFileCacheWrite(&scalar.block, &scalar.request_block, nullptr, nullptr, 8, nullptr, 0, 0);
    CHECK(udaNumErrors() == 0);
    unsetenv("UDA_CACHE_DIR");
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
    uda::cache::free_cache();
}
#endif
