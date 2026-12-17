// A put must free the request block it builds, on every path. The puts here go to a port nothing listens on, so the
// request is built and handed to idamClient, which fails: the same block as any put, with no server needed. The heap
// in use after many puts must not grow with their number.
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>

#include <client/udaGetAPI.h>
#include <clientserver/errorLog.h>
#include <client/udaPutAPI.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaStructs.h>

#if defined(__APPLE__)
#  include <malloc/malloc.h>
static size_t heap_in_use()
{
    malloc_statistics_t stats;
    malloc_zone_statistics(nullptr, &stats);
    return stats.size_in_use;
}
#else
#  include <malloc.h>
static size_t heap_in_use()
{
#  if defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 33)
    return mallinfo2().uordblks;
#  else
    return static_cast<size_t>(mallinfo().uordblks);
#  endif
}
#endif

namespace {

constexpr int calls = 100;
// All the puts together: a leaked request block is about 50 kB each, 5 MB for 100. What is left is allocator noise.
constexpr size_t allowed_growth = 100 * 1024;

struct Env {
    Env()
    {
        setenv("UDA_HOST", "127.0.0.1", 1);
        setenv("UDA_PORT", "1", 1); // refused
        setenv("UDA_MAX_SOCKET_DELAY", "0", 1);
        setenv("UDA_MAX_SOCKET_ATTEMPTS", "1", 1);
        setenv("UDA_LOG_LEVEL", "ERROR", 1);
        setenv("UDA_LOG", "/tmp/", 1);
    }
} env;

int put_one()
{
    PUTDATA_BLOCK block;
    initIdamPutDataBlock(&block);
    return idamPutAPI("TESTPLUGIN::puttest(path=/nonexistent)", &block);
}

int put_list_one()
{
    PUTDATA_BLOCK_LIST list;
    initPutDataBlockList(&list);
    return idamPutListAPI("TESTPLUGIN::puttest(path=/nonexistent)", &list);
}

template <typename F> size_t growth_over_puts(F put)
{
    REQUIRE(put() < 0); // nothing is listening
    put();
    const size_t before = heap_in_use();
    for (int i = 0; i < calls; ++i) {
        put();
        closeUdaError(); // a failed call leaves its error record on the client's stack (about 2 kB) until it is closed
    }
    const size_t after = heap_in_use();
    return after > before ? after - before : 0;
}

} // namespace

TEST_CASE("idamPutAPI does not leak its request block", "[put][client]")
{
    CHECK(growth_over_puts(put_one) < allowed_growth);
}

TEST_CASE("idamPutListAPI does not leak its request block", "[put][client]")
{
    CHECK(growth_over_puts(put_list_one) < allowed_growth);
}

TEST_CASE("a put whose instruction cannot be built does not leak", "[put][client]")
{
    const std::string too_long(11000, 'x'); // longer than a signal may be (MAXMETA)
    auto bad = [&] {
        PUTDATA_BLOCK block;
        initIdamPutDataBlock(&block);
        return idamPutAPI(too_long.c_str(), &block);
    };
    CHECK(growth_over_puts(bad) < allowed_growth);
}

TEST_CASE("a get whose request cannot be built does not leak", "[get][client]")
{
    const std::string too_long(11000, 'x'); // longer than a signal may be (MAXMETA)
    auto bad_get = [&] { return idamGetAPI(too_long.c_str(), ""); };
    CHECK(growth_over_puts(bad_get) < allowed_growth);

    const char* signals[2] = {"HELP::help()", too_long.c_str()}; // the second fails after the first was built
    const char* sources[2] = {"", ""};
    int handles[2];
    auto bad_batch = [&] { return idamGetBatchAPI(signals, sources, 2, handles); };
    CHECK(growth_over_puts(bad_batch) < allowed_growth);
}

TEST_CASE("a client that only ever fails to build a get does not grow, with no closeUdaError", "[get][client]")
{
    const std::string too_long(11000, 'x');
    const char* signals[2] = {"HELP::help()", too_long.c_str()};
    const char* sources[2] = {"", ""};
    int handles[2];
    for (int round = 0; round < 2; ++round) {
        const bool batch = round == 1;
        auto fail = [&] { return batch ? idamGetBatchAPI(signals, sources, 2, handles) : idamGetAPI(too_long.c_str(), ""); };
        fail();
        fail();
        const size_t before = heap_in_use();
        for (int i = 0; i < calls; ++i) {
            fail();     // the error stack is not closed: each call must clear what the one before left
        }
        const size_t after = heap_in_use();
        CHECK((after > before ? after - before : 0) < 10 * 1024);
    }
}
