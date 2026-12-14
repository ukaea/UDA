// A put must free the request block it builds, on every path. The puts here go to a port nothing listens on, so the
// request is built and handed to idamClient, which fails: the same block as any put, with no server needed. The heap
// in use after many puts must not grow with their number.
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>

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

constexpr int puts = 100;
// A leaked request block is about 33 kB; the heap is allowed a little unrelated growth (connection state, logs)
constexpr size_t allowed_growth = 200 * 1024; // all puts together, against about 3 MB leaked

struct Env {
    Env()
    {
        setenv("UDA_HOST", "127.0.0.1", 1);
        setenv("UDA_PORT", "1", 1); // refused
        setenv("UDA_MAX_SOCKET_DELAY", "0", 1);
        setenv("UDA_MAX_SOCKET_ATTEMPTS", "1", 1);
        setenv("UDA_LOG_LEVEL", "NONE", 1);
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
    for (int i = 0; i < puts; ++i) {
        put();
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
    const std::string too_long(2000, 'x'); // longer than a signal may be
    auto bad = [&] {
        PUTDATA_BLOCK block;
        initIdamPutDataBlock(&block);
        return idamPutAPI(too_long.c_str(), &block);
    };
    CHECK(growth_over_puts(bad) < allowed_growth);
}
