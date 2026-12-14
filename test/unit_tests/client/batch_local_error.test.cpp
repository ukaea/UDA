// The error of a batch request that fails the client's own checks (before anything is sent): it is that request's own
// error, whatever failed before in the process. No server is needed: a batch whose requests all fail locally sends nothing.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include <client/accAPI.h>
#include <client/udaGetAPI.h>
#include <clientserver/udaErrors.h>

namespace {

struct Outcome {
    int rc;
    UDA_BATCH_ITEM item;
    UDA_BATCH_ERROR failure;
};

const char* const signal_name = "HELP::help()";

// One request, whose source is too long for the client to send
Outcome long_source(UDA_BATCH_ERROR_POLICY policy)
{
    const std::string source(1100, 'x');
    const char* signals[1] = {signal_name};
    const char* sources[1] = {source.c_str()};
    Outcome out{};
    out.rc = idamGetBatchAPIEx(signals, sources, 1, policy, &out.item, &out.failure);
    return out;
}

// A call that fails as a whole for an unrelated reason
int invalid_count(UDA_BATCH_ERROR_POLICY policy)
{
    const char* signals[1] = {signal_name};
    const char* sources[1] = {""};
    UDA_BATCH_ITEM item{};
    UDA_BATCH_ERROR failure{};
    return idamGetBatchAPIEx(signals, sources, -1, policy, &item, &failure);
}

} // namespace

TEST_CASE("a batch request that fails locally reports its own error, not an earlier call's", "[batch][client]")
{
    SECTION("collect") {
        const Outcome first = long_source(UDA_BATCH_COLLECT);
        CHECK(first.rc == 0);
        CHECK(first.item.handle == -1);
        CHECK(first.item.error.index == 0);
        CHECK(first.item.error.code == SOURCE_ARG_TOO_LONG);
        CHECK(std::string(first.item.error.message).find("too long") != std::string::npos);

        CHECK(invalid_count(UDA_BATCH_COLLECT) == -UDA_INVALID_BATCH_ARGUMENT);

        const Outcome again = long_source(UDA_BATCH_COLLECT);
        CHECK(again.rc == 0);
        CHECK(again.item.error.code == first.item.error.code);
        CHECK(std::string(again.item.error.message) == first.item.error.message);
    }

    SECTION("raise") {
        const Outcome first = long_source(UDA_BATCH_RAISE);
        CHECK(first.rc == -SOURCE_ARG_TOO_LONG);
        CHECK(first.failure.index == 0);
        CHECK(first.failure.code == SOURCE_ARG_TOO_LONG);
        CHECK(std::string(first.failure.message).find("too long") != std::string::npos);

        CHECK(invalid_count(UDA_BATCH_RAISE) == -UDA_INVALID_BATCH_ARGUMENT);

        const Outcome again = long_source(UDA_BATCH_RAISE);
        CHECK(again.rc == first.rc);
        CHECK(again.failure.code == first.failure.code);
        CHECK(std::string(again.failure.message) == first.failure.message);
    }
}

TEST_CASE("each locally failing request of a collected batch has its own error", "[batch][client]")
{
    const std::string long_source_text(1100, 'x');
    const char* signals[2] = {signal_name, signal_name};
    const char* sources[2] = {long_source_text.c_str(), nullptr};    // too long; not a string at all
    UDA_BATCH_ITEM items[2] = {};
    UDA_BATCH_ERROR failure{};

    // An unrelated failure first, to leave an error behind in the client
    CHECK(invalid_count(UDA_BATCH_COLLECT) == -UDA_INVALID_BATCH_ARGUMENT);

    CHECK(idamGetBatchAPIEx(signals, sources, 2, UDA_BATCH_COLLECT, items, &failure) == 0);
    CHECK(items[0].error.index == 0);
    CHECK(items[0].error.code == SOURCE_ARG_TOO_LONG);
    CHECK(items[1].error.index == 1);
    CHECK(items[1].error.code == UDA_INVALID_BATCH_ARGUMENT);
    CHECK(std::string(items[1].error.message).find("must be strings") != std::string::npos);
}

TEST_CASE("the original batch call reports its own failure, not the previous call's message", "[batch][client]")
{
    const std::string long_source_text(1100, 'x');
    const char* signals[1] = {signal_name};
    const char* long_sources[1] = {long_source_text.c_str()};
    int handle = 0;

    // A request the client cannot send: its error, readable through the accessors for the returned code
    const int first = idamGetBatchAPI(signals, long_sources, 1, &handle);
    REQUIRE(first < 0);
    CHECK(getIdamErrorCode(first) == -first);
    CHECK(std::string(getIdamErrorMsg(first)).find("too long") != std::string::npos);

    // A different failure after it must not report the first one's message
    const int second = idamGetBatchAPI(signals, long_sources, -1, &handle);
    CHECK(second == -UDA_INVALID_BATCH_ARGUMENT);
    CHECK(std::string(getIdamErrorMsg(second)) == "Invalid batch arguments");
    CHECK(getIdamErrorCode(second) == UDA_INVALID_BATCH_ARGUMENT);

    // And back again
    const int third = idamGetBatchAPI(signals, long_sources, 1, &handle);
    CHECK(third == first);
    CHECK(std::string(getIdamErrorMsg(third)).find("too long") != std::string::npos);
}
