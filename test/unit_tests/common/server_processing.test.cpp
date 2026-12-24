#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/compressDimInternal.h>
#include <clientserver/udaTypes.h>
#include <server/serverProcessing.h>

#include <clientserver/errorLog.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

// A rank 1 data block whose only dimension is a compressed linear model with no array.
struct Scalarish {
    DATA_BLOCK db{};
    DIMS* dim;

    Scalarish(int method, double dim0, double diff, int dim_n = 10)
    {
        dim = static_cast<DIMS*>(calloc(1, sizeof(DIMS)));
        dim->data_type = UDA_TYPE_DOUBLE;
        dim->dim_n = dim_n;
        dim->compressed = 1;
        dim->method = method;
        dim->dim0 = dim0;
        dim->diff = diff;
        db.rank = 1;
        db.dims = dim;
    }
    ~Scalarish() { free(db.dims); }
};

} // namespace

TEST_CASE("get_scalar reduces only dimensions that are all zero", "[serverProcessing]")
{
    CLIENT_BLOCK client_block = {0};
    client_block.get_scalar = 1;

    // GENERATE reruns the whole test case for each method (SECTIONs inside a plain loop would run for the first only)
    const int method = GENERATE(UDA_DIM_METHOD_LINEAR, UDA_DIM_METHOD_LINEAR_FMA);
    CAPTURE(method);

    SECTION("origin and step zero: all zero, reduced") {
        Scalarish s(method, 0.0, 0.0);
        serverProcessing(client_block, &s.db);
        CHECK(s.db.rank == 0);
        s.db.dims = nullptr;
        s.dim = nullptr;
    }
    SECTION("zero origin but a step: a varying axis (0, 1, 2 ...), kept") {
        Scalarish s(method, 0.0, 1.0);
        serverProcessing(client_block, &s.db);
        CHECK(s.db.rank == 1);
    }
    SECTION("non-zero origin, no step: constant but not zero, kept") {
        Scalarish s(method, 5.0, 0.0);
        serverProcessing(client_block, &s.db);
        CHECK(s.db.rank == 1);
    }
    SECTION("one element, zero origin, any step: its only value is zero, reduced") {
        Scalarish s(method, 0.0, 1.0, 1);
        serverProcessing(client_block, &s.db);
        CHECK(s.db.rank == 0);
        s.db.dims = nullptr;
        s.dim = nullptr;
    }
    SECTION("one element, non-zero origin, kept") {
        Scalarish s(method, 5.0, 0.0, 1);
        serverProcessing(client_block, &s.db);
        CHECK(s.db.rank == 1);
    }
    SECTION("non-zero origin and step, kept") {
        Scalarish s(method, 5.0, 1.0);
        serverProcessing(client_block, &s.db);
        CHECK(s.db.rank == 1);
    }
}

TEST_CASE("get_dimdble casts a linear dimension, including method 4, to double", "[serverProcessing]")
{
    CLIENT_BLOCK client_block = {0};
    client_block.get_dimdble = 1;

    for (int method : {UDA_DIM_METHOD_LINEAR, UDA_DIM_METHOD_LINEAR_FMA}) {
        Scalarish s(method, 5.0, 0.25);
        s.dim->data_type = UDA_TYPE_FLOAT;
        s.db.order = 0;
        REQUIRE(serverProcessing(client_block, &s.db) == 0);
        CHECK(s.dim->data_type == UDA_TYPE_DOUBLE);
        CHECK(s.dim->compressed == 1);
        CHECK(s.dim->method == method);
        CHECK(s.dim->dim0 == 5.0);
        CHECK(s.dim->diff == 0.25);
    }
}

namespace {

template <typename T>
char* heap_copy(const std::vector<T>& v)
{
    auto* p = static_cast<char*>(malloc(v.size() * sizeof(T)));
    std::memcpy(p, v.data(), v.size() * sizeof(T));
    return p;
}

// A rank 1 block whose dimension holds a model of the integer type T, as a plugin supplies it, and the values it stands for
template <typename T>
struct Wide {
    DATA_BLOCK db{};
    std::vector<T> expected;

    Wide(int type, int method, T origin)
    {
        const auto plus = [origin](int n) { return static_cast<T>(origin + n); };
        auto* d = static_cast<DIMS*>(calloc(1, sizeof(DIMS)));
        db.rank = 1;
        db.order = 0;
        db.dims = d;
        d->data_type = type;
        d->compressed = 1;
        d->method = method;
        switch (method) {
            case 1:
                d->dim_n = 5;
                d->udoms = 2;
                d->sams = reinterpret_cast<int*>(heap_copy<int>({3, 2}));
                d->offs = heap_copy<T>({origin, 7});
                d->ints = heap_copy<T>({10, 3});
                expected = {origin, plus(10), plus(20), 7, 10};
                break;
            case 2:
                d->dim_n = 4;
                d->udoms = 4;
                expected = {origin, 5, plus(3), 0};
                d->offs = heap_copy(expected);
                break;
            case 3:
                d->dim_n = 4;
                d->udoms = 4;
                d->offs = heap_copy<T>({origin});
                d->ints = heap_copy<T>({10});
                expected = {origin, plus(10), plus(20), plus(30)};
                break;
            default:    // 0 and 4
                d->dim_n = 4;
                d->dim0 = static_cast<double>(origin);
                d->diff = 10.0;
                expected = {origin, plus(10), plus(20), plus(30)};
                break;
        }
    }
    ~Wide()
    {
        free(db.dims->dim);
        free(db.dims->sams);
        free(db.dims->offs);
        free(db.dims->ints);
        free(db.dims);
    }
    Wide(const Wide&) = delete;
    Wide& operator=(const Wide&) = delete;
};

template <typename T>
void require_cast_to_double(int type, const std::vector<T>& origins, const CLIENT_BLOCK& client_block)
{
    for (int method : {0, 1, 2, 3, 4}) {
        for (T origin : origins) {
            CAPTURE(type, method, origin);
            // What the client gets without the cast. Models are evaluated in double, so beyond 2^53 only the explicit
            // values of method 2 are exact.
            Wide<T> plain(type, method, origin);
            REQUIRE(expandDim(plain.db.dims) == 0);
            const T* x = reinterpret_cast<const T*>(plain.db.dims->dim);
            const std::vector<T> uncast(x, x + plain.db.dims->dim_n);
            if (method == 2 || std::fabs(static_cast<double>(origin)) < 9007199254740992.0 - 100) {
                REQUIRE(uncast == plain.expected);
            }

            Wide<T> s(type, method, origin);
            REQUIRE(serverProcessing(client_block, &s.db) == 0);
            DIMS* d = s.db.dims;
            REQUIRE(d->data_type == UDA_TYPE_DOUBLE);
            REQUIRE(expandDim(d) == 0);
            REQUIRE(d->dim_n == static_cast<int>(uncast.size()));
            const double* values = reinterpret_cast<const double*>(d->dim);
            for (int i = 0; i < d->dim_n; ++i) {
                CAPTURE(i);
                REQUIRE(values[i] == static_cast<double>(uncast[i]));
            }
        }
    }
}

} // namespace

TEST_CASE("get_dimdble and get_timedble cast 64-bit integer dimensions to double in every method", "[serverProcessing]")
{
    CLIENT_BLOCK client_block = {0};
    SECTION("get_dimdble") { client_block.get_dimdble = 1; }
    SECTION("get_timedble") { client_block.get_timedble = 1; }

    require_cast_to_double<int64_t>(UDA_TYPE_LONG64, {0, -25, INT64_C(1) << 40, -(INT64_C(1) << 40), INT64_C(1764633600123456789)},
                                    client_block);
    require_cast_to_double<uint64_t>(UDA_TYPE_UNSIGNED_LONG64, {0, 25, UINT64_C(1) << 40, UINT64_C(1) << 63}, client_block);
}

TEST_CASE("get_dimdble and get_timedble cast char dimensions to double as signed values", "[serverProcessing]")
{
    CLIENT_BLOCK client_block = {0};
    SECTION("get_dimdble") { client_block.get_dimdble = 1; }
    SECTION("get_timedble") { client_block.get_timedble = 1; }

    require_cast_to_double<signed char>(UDA_TYPE_CHAR, {0, -25, -128, 90}, client_block);
}

TEST_CASE("get_timedble leaves a 64-bit dimension that is not the time dimension alone", "[serverProcessing]")
{
    CLIENT_BLOCK client_block = {0};
    client_block.get_timedble = 1;
    Wide<int64_t> s(UDA_TYPE_LONG64, 2, 100);
    s.db.order = -1;
    REQUIRE(serverProcessing(client_block, &s.db) == 0);
    REQUIRE(s.db.dims->data_type == UDA_TYPE_LONG64);
}

TEST_CASE("prepareDimsForClient rejects data that has a rank but no dimensions", "[serverProcessing]")
{
    // A plugin that fails part way can leave rank set with dims never allocated; reportToClient still prepares it.
    for (unsigned int rank : {1u, 2u, 3u}) {
        DATA_BLOCK db{};
        db.rank = rank;
        db.dims = nullptr;
        db.data_n = 10;

        const int err = prepareDimsForClient(&db);

        REQUIRE(err != 0);
        REQUIRE(db.data_n == 0);
        REQUIRE(db.rank == 0);
    }
}

TEST_CASE("prepareDimsForClient makes an empty block with a rank but no dimensions consistent", "[serverProcessing]")
{
    for (unsigned int rank : {1u, 2u, 3u}) {
        DATA_BLOCK db{};
        db.rank = rank;
        db.dims = nullptr;
        db.data_n = 0;

        REQUIRE(prepareDimsForClient(&db) == 0);
        REQUIRE(db.rank == 0);
    }
}

TEST_CASE("checkDimsBeforeProcessing gives missing dimensions their own message", "[serverProcessing]")
{
    DATA_BLOCK db{};
    db.rank = 2;
    db.data_n = 4;
    closeUdaError();
    REQUIRE(checkDimsBeforeProcessing(&db) != 0);
    UDA_ERROR_STACK errors;
    errors.nerrors = 0;
    concatUdaError(&errors);
    closeUdaError();
    REQUIRE(errors.nerrors == 1);
    REQUIRE(std::string(errors.idamerror[0].msg).find("without its dimensions") != std::string::npos);
}

TEST_CASE("prepareDimsForClient accepts a rank 0 block without dimensions", "[serverProcessing]")
{
    DATA_BLOCK db{};
    db.rank = 0;
    db.dims = nullptr;
    REQUIRE(prepareDimsForClient(&db) == 0);
}
