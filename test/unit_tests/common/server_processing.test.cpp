#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/compressDimInternal.h>
#include <clientserver/udaTypes.h>
#include <server/serverProcessing.h>

#include <clientserver/errorLog.h>

#include <cstdlib>
#include <string>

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
