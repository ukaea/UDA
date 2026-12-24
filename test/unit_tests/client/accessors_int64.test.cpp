// The accessors that copy data, dimensions and their errors into a caller's float or double array convert the 64-bit
// integer types like any other: a missing case returns nothing and leaves the caller's array as it was.
// UDA_TYPE_CHAR is a signed type, also where plain char is unsigned, as on Linux arm64 (or with -funsigned-char).
// Data and dimensions that have no errors give errors of zero.

#include <catch2/catch_test_macros.hpp>

#include <client/accAPI.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaTypes.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

constexpr int N = 4;

template <typename T>
char* heap_copy(const std::vector<T>& v)
{
    auto* p = static_cast<char*>(malloc(v.size() * sizeof(T)));
    std::memcpy(p, v.data(), v.size() * sizeof(T));
    return p;
}

template <typename T>
struct Values {
    std::vector<T> data;
    std::vector<T> data_hi;
    std::vector<T> data_lo;
    std::vector<T> dim;
    std::vector<T> dim_hi;
    std::vector<T> dim_lo;
};

// A data block with one dimension, everything in it of the type T, freed with the handle
template <typename T>
int make_block(int type, const Values<T>& v, bool errors)
{
    const int handle = udaGetNewDataHandle();
    REQUIRE(handle >= 0);
    DATA_BLOCK* block = getIdamDataBlock(handle);
    initDataBlock(block);
    block->data_type = type;
    block->data_n = N;
    block->data = heap_copy(v.data);
    block->rank = 1;
    block->dims = static_cast<DIMS*>(malloc(sizeof(DIMS)));
    initDimBlock(block->dims);
    block->dims[0].data_type = type;
    block->dims[0].dim_n = N;
    block->dims[0].dim = heap_copy(v.dim);
    if (errors) {
        block->error_type = type;
        block->errasymmetry = 1;
        block->errhi = heap_copy(v.data_hi);
        block->errlo = heap_copy(v.data_lo);
        block->dims[0].error_type = type;
        block->dims[0].errasymmetry = 1;
        block->dims[0].errhi = heap_copy(v.dim_hi);
        block->dims[0].errlo = heap_copy(v.dim_lo);
    }
    return handle;
}

template <typename F, typename T>
void check(const std::vector<F>& got, const std::vector<T>& expected)
{
    for (int i = 0; i < N; ++i) {
        CAPTURE(i);
        CHECK(got[i] == static_cast<F>(expected[i]));
    }
}

template <typename T>
void check_accessors(int type, const Values<T>& v)
{
    const std::vector<float> untouched(N, -999.0f);
    const std::vector<T> zeros(N, 0);
    std::vector<float> f;
    std::vector<double> d(N, -999.0);

    const int handle = make_block(type, v, true);

    getIdamFloatData(handle, (f = untouched).data());
    check(f, v.data);
    getIdamDoubleData(handle, d.data());
    check(d, v.data);
    getIdamFloatDimData(handle, 0, (f = untouched).data());
    check(f, v.dim);
    d.assign(N, -999.0);
    getIdamDoubleDimData(handle, 0, d.data());
    check(d, v.dim);

    getIdamFloatError(handle, (f = untouched).data());
    check(f, v.data_hi);
    getIdamFloatAsymmetricError(handle, 0, (f = untouched).data());
    check(f, v.data_lo);

    getIdamFloatDimError(handle, 0, (f = untouched).data());
    check(f, v.dim_hi);
    getIdamFloatDimAsymmetricError(handle, 0, 1, (f = untouched).data());
    check(f, v.dim_hi);
    getIdamFloatDimAsymmetricError(handle, 0, 0, (f = untouched).data());
    check(f, v.dim_lo);

    getIdamDataBlock(handle)->dims[0].errasymmetry = 0;     // symmetric: the lower error is the upper one
    getIdamFloatDimAsymmetricError(handle, 0, 0, (f = untouched).data());
    check(f, v.dim_hi);
    udaFree(handle);

    // No errors were sent: zeros, of the data's type
    const int plain = make_block(type, v, false);
    getIdamFloatError(plain, (f = untouched).data());
    check(f, zeros);
    getIdamFloatDimError(plain, 0, (f = untouched).data());
    check(f, zeros);
    udaFree(plain);
}

} // namespace

TEST_CASE("float and double accessors convert LONG64", "[accessors]")
{
    const int64_t big = INT64_C(1) << 40;
    check_accessors<int64_t>(UDA_TYPE_LONG64, {{big, -big, 0, 5}, {1, big, 3, 4}, {-1, -big, 5, 6}, {-big, 7, big, big + 3},
                                               {10, big + 1, 12, 13}, {-10, -11, -big, 0}});
}

TEST_CASE("float and double accessors convert UNSIGNED_LONG64", "[accessors]")
{
    const uint64_t big = UINT64_C(1) << 63;
    check_accessors<uint64_t>(UDA_TYPE_UNSIGNED_LONG64, {{big, 1, 0, 5}, {1, big, 3, 4}, {7, 8, big, 6}, {0, 7, big, big + 3},
                                                         {10, big + 1, 12, 13}, {20, 21, big, 0}});
}

TEST_CASE("float and double accessors convert CHAR as a signed type", "[accessors]")
{
    check_accessors<signed char>(UDA_TYPE_CHAR, {{-128, -1, 0, 127}, {-2, 1, -100, 4}, {-3, 2, -101, 5}, {-4, -5, 6, 7},
                                                 {-6, 8, -9, 10}, {-7, 11, -12, 13}});
}

namespace {

constexpr int LARGE = 40000;        // bytes: freed memory of this size is given out again as it was left

void leave_used_memory()
{
    void* blocks[64];
    for (auto& block : blocks) {
        block = malloc(LARGE);
        std::memset(block, 'x', LARGE);
    }
    for (auto& block : blocks) {
        free(block);
    }
}

bool all_zero(const char* errors)
{
    return errors != nullptr && std::vector<char>(errors, errors + LARGE) == std::vector<char>(LARGE, 0);
}

} // namespace

TEST_CASE("single byte data without errors have errors of zero", "[accessors]")
{
    for (int type : {UDA_TYPE_CHAR, UDA_TYPE_UNSIGNED_CHAR, UDA_TYPE_STRING, UDA_TYPE_CAPNP, UDA_TYPE_OPAQUE}) {
        for (int asymmetry : {0, 1}) {
            CAPTURE(type, asymmetry);
            const int handle = udaGetNewDataHandle();
            REQUIRE(handle >= 0);
            DATA_BLOCK* block = getIdamDataBlock(handle);
            initDataBlock(block);
            block->data_type = type;
            block->data_n = LARGE;
            block->data = heap_copy(std::vector<char>(LARGE, 'a'));
            block->errasymmetry = asymmetry;
            leave_used_memory();
            CHECK(all_zero(getIdamError(handle)));
            CHECK(all_zero(getIdamAsymmetricError(handle, 0)));
            udaFree(handle);
        }
    }
}

TEST_CASE("a single byte dimension without errors has errors of zero", "[accessors]")
{
    const Values<char> v = {{'a', 'b', 'c', 'd'}, {}, {}, {'e', 'f', 'g', 'h'}, {}, {}};
    const std::vector<char> zeros(N, 0);
    for (int type : {UDA_TYPE_CHAR, UDA_TYPE_UNSIGNED_CHAR}) {
        for (int asymmetry : {0, 1}) {
            CAPTURE(type, asymmetry);
            const int handle = make_block(type, v, false);
            getIdamDataBlock(handle)->dims[0].errasymmetry = asymmetry;
            const char* above = getIdamDimError(handle, 0);
            REQUIRE(above != nullptr);
            CHECK(std::vector<char>(above, above + N) == zeros);
            const char* below = getIdamDimAsymmetricError(handle, 0, 0);
            REQUIRE(below != nullptr);
            CHECK(std::vector<char>(below, below + N) == zeros);
            udaFree(handle);
        }
    }
}
