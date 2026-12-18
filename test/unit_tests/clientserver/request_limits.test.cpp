// The request builder (udaMakeRequestData) fills fixed fields of the request from the text of the request. A text that
// does not fit is refused with an error, and the fields around it are left as they were. The checks are on behaviour:
// a write past a field inside the request structure is not seen by a sanitizer.
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <clientserver/initStructs.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaDiagnostics.h>
#include <plugins/pluginStructs.h>

namespace {

constexpr int CANARY = 0x5a5a5a5a;

struct Builder {
    std::unique_ptr<REQUEST_DATA> request{new REQUEST_DATA};
    ENVIRONMENT environment = {};
    PLUGINLIST plugins = {};
    UDA_ERROR_STACK errors = {};
    UDA_DIAGNOSTICS diag = {};

    Builder()
    {
        initRequestData(request.get());
        std::strcpy(environment.api_delim, "::");
        std::strcpy(environment.api_archive, "UDA");
        std::strcpy(environment.api_device, "UDA");
        diag.error_function = udaErrorStackSink;
        diag.error_context = &errors;
        request->put = CANARY;    // follows the fields that are filled from the text
    }

    int build(const std::string& signal, const std::string& source = "")
    {
        std::strcpy(request->signal, signal.c_str());
        std::strcpy(request->source, source.c_str());
        return udaMakeRequestData(&diag, request.get(), plugins, &environment);
    }
};

std::string components(int count)
{
    std::string text;
    for (int i = 0; i < count; ++i) {
        text += (i ? "," : "") + std::to_string(i);
    }
    return text;
}

} // namespace

TEST_CASE("a bracket subset has as many components as there are dimensions at most", "[request-limits]")
{
    for (int count : {1, 2, UDA_MAX_DATA_RANK}) {
        INFO("components " << count);
        Builder builder;
        REQUIRE(builder.build("signal[" + components(count) + "]") == 0);
        CHECK(builder.request->datasubset.nbound == count);
        for (int i = 0; i < count; ++i) {
            CHECK(builder.request->datasubset.lbindex[i].value == i);
        }
        CHECK(builder.request->put == CANARY);
    }
}

TEST_CASE("a bracket subset with more components than dimensions is refused", "[request-limits]")
{
    for (int count : {UDA_MAX_DATA_RANK + 1, 16, 200}) {
        INFO("components " << count);
        Builder builder;
        CHECK(builder.build("signal[" + components(count) + "]") != 0);
        CHECK(builder.request->datasubset.nbound <= UDA_MAX_DATA_RANK);
        CHECK(builder.errors.nerrors > 0);
        CHECK(builder.request->put == CANARY);
        CHECK(builder.request->nameValueList.pairCount == 0);
    }
}

TEST_CASE("the index before the largest is accepted and the largest is refused", "[request-limits]")
{
    Builder ok;
    CHECK(ok.build("signal[9223372036854775806]") == 0);
    Builder refused;
    CHECK(refused.build("signal[9223372036854775807]") != 0);
}

TEST_CASE("the text of a subset fills the field up to its terminator, and no further", "[request-limits]")
{
    // The text kept is the bracket and what is inside it, so the longest that fits is STRING_LENGTH - 1 characters
    for (size_t length : {size_t{10}, size_t{STRING_LENGTH - 1}}) {
        INFO("subset text of " << length);
        Builder builder;
        REQUIRE(builder.build("signal[" + std::string(length - 2, ' ') + "5]") == 0);
        CHECK(std::strlen(builder.request->subset) == length);
        CHECK(builder.request->datasubset.nbound == 1);
        CHECK(builder.request->datasubset.lbindex[0].value == 5);
        CHECK(builder.request->put == CANARY);
    }
}

TEST_CASE("subset text that does not fit its field is refused and the fields after it are untouched", "[request-limits]")
{
    for (size_t length : {size_t{STRING_LENGTH}, size_t{STRING_LENGTH + 1}, size_t{1500}, size_t{6000}}) {
        INFO("subset text of " << length);
        Builder builder;
        CHECK(builder.build("signal[" + std::string(length - 2, ' ') + "5]") != 0);
        // the structure that follows the field, parsed before the text is copied, is as the parser left it
        CHECK(builder.request->datasubset.nbound <= 1);
        CHECK(builder.request->datasubset.lbindex[0].value != 0x20202020);
        CHECK(builder.errors.nerrors > 0);
        CHECK(builder.request->put == CANARY);
    }
}
