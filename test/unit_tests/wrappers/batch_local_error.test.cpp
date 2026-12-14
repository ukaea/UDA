// The C++ client's batch error for a request that fails the client's own checks: the request's own error even after an
// unrelated failed call in the process (see test/unit_tests/client/batch_local_error.test.cpp). No server is needed.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include <client/udaGetAPI.h>
#include <clientserver/udaErrors.h>
#include <wrappers/c++/client.hpp>

TEST_CASE("get_batch reports the error of a request that fails locally, whatever failed before", "[batch][cpp]")
{
    const std::string too_long(1100, 'x');
    const char* signal = "HELP::help()";
    uda::Client client;

    const auto unrelated_failure = [&] {
        UDA_BATCH_ITEM item{};
        UDA_BATCH_ERROR failure{};
        return idamGetBatchAPIEx(&signal, &signal, -1, UDA_BATCH_RAISE, &item, &failure);
    };

    SECTION("raise") {
        for (int round = 0; round < 2; ++round) {
            REQUIRE(unrelated_failure() == -UDA_INVALID_BATCH_ARGUMENT);
            try {
                client.get_batch({signal}, too_long, uda::BatchErrorPolicy::Raise);
                FAIL("get_batch did not throw");
            } catch (const uda::BatchServerException& ex) {
                CHECK(ex.error().index == 0);
                CHECK(ex.error().code == SOURCE_ARG_TOO_LONG);
                CHECK(std::string(ex.error().message).find("too long") != std::string::npos);
            }
        }
    }

    SECTION("collect") {
        for (int round = 0; round < 2; ++round) {
            REQUIRE(unrelated_failure() == -UDA_INVALID_BATCH_ARGUMENT);
            const auto items = client.get_batch({signal}, too_long, uda::BatchErrorPolicy::Collect);
            REQUIRE(items.size() == 1);
            REQUIRE(items[0].error.has_value());
            CHECK(items[0].error->code == SOURCE_ARG_TOO_LONG);
            CHECK(items[0].error->message.find("too long") != std::string::npos);
        }
    }
}
