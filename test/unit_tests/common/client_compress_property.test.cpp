// The wire layout of compressDim is covered by test/unit_tests/clientserver/protocol_layout.test.cpp.
#include <catch2/catch_test_macros.hpp>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>

TEST_CASE("noDimCompression property controls the client block compressDim field", "[compress_dim][client]")
{
    auto compress_dim_sent = [] {
        CLIENT_BLOCK block;
        initClientBlock(&block, 0, "");
        updateClientBlock(&block, udaClientFlags(), 0);
        return block.compressDim;
    };

    udaResetProperties();
    REQUIRE(udaGetProperty("noDimCompression") == 0);
    REQUIRE(compress_dim_sent() == COMPRESS_DIM);

    udaSetProperty("noDimCompression");
    REQUIRE(udaGetProperty("noDimCompression") == 1);
    REQUIRE(compress_dim_sent() == 0);

    SECTION("udaResetProperty restores compression") {
        udaResetProperty("noDimCompression");
        REQUIRE(compress_dim_sent() == COMPRESS_DIM);
    }
    SECTION("udaResetProperties restores compression") {
        udaResetProperties();
        REQUIRE(udaGetProperty("noDimCompression") == 0);
        REQUIRE(compress_dim_sent() == COMPRESS_DIM);
    }
}
