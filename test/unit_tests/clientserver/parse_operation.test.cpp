// The parser of the operations of a server-side subset (parseOperation.cpp), used for the subset function and for XML
// subset actions. Text it cannot convert is refused with an error: it never throws. Forms that work keep their result.
#include <catch2/catch_test_macros.hpp>

#include <climits>
#include <cstring>
#include <string>
#include <vector>

#include <clientserver/initStructs.h>
#include <clientserver/parseOperation.h>
#include <clientserver/parseXML.h>

namespace {

SUBSET make(const std::vector<std::string>& operations)
{
    SUBSET subset;
    initSubset(&subset);
    subset.nbound = static_cast<int>(operations.size());
    for (size_t i = 0; i < operations.size(); ++i) {
        std::strcpy(subset.operation[i], operations[i].c_str());
        subset.dimid[i] = static_cast<int>(i);
    }
    return subset;
}

} // namespace

TEST_CASE("operations that cannot be converted are refused with an error", "[parse-operation]")
{
    const char* refused[] = {
        ">=1", ">1", "<=1", "<1", "=1", "!=1", "!<=5", "!>=5", "~3", ">=0.05", "abc", "1.5", "", "1:abc", "abc:1", "1:2:x",
        "1:2:3:4", "99999999999999999999", "-99999999999999999999", "1:99999999999999999999", "1:2:99999999999999999999",
        "9223372036854775807", "0x10", "1 2",
    };
    for (const char* operation : refused) {
        INFO("operation [" << operation << "]");
        SUBSET subset = make({operation});
        int rc = 0;
        REQUIRE_NOTHROW(rc = parseOperation(&subset));
        CHECK(rc != 0);
    }
}

TEST_CASE("a refused operation among others is refused, wherever it is", "[parse-operation]")
{
    SUBSET subset = make({"1:3", "*", ">=2"});
    int rc = 0;
    REQUIRE_NOTHROW(rc = parseOperation(&subset));
    CHECK(rc != 0);
}

TEST_CASE("more operations than the subset holds are refused", "[parse-operation]")
{
    SUBSET subset = make({"1"});
    subset.nbound = UDA_MAX_DATA_RANK + 1;
    CHECK(parseOperation(&subset) != 0);
    subset.nbound = -1;
    CHECK(parseOperation(&subset) != 0);
}

TEST_CASE("operations that are accepted give the same bounds as before", "[parse-operation]")
{
    struct Expected {
        const char* text;
        bool lower_set;
        long lower;
        bool upper_set;
        long upper;
        bool stride_set;
        long stride;
        const char* stored;
    };
    const Expected accepted[] = {
        {"5", true, 5, true, 6, false, 0, ":"},         {"[5]", true, 5, true, 6, false, 0, ":"},
        {"0", true, 0, true, 1, false, 0, ":"},         {"-1", true, -1, true, 0, false, 0, ":"},
        {"2:7", true, 2, true, 7, false, 0, ":"},       {":7", false, 0, true, 7, false, 0, ":"},
        {"2:", true, 2, false, 0, false, 0, ":"},       {"1:9:2", true, 1, true, 9, true, 2, ":"},
        {"[1:9]", true, 1, true, 9, false, 0, ":"},     {"#:5", false, 0, true, 5, false, 0, ":"},
        {"*", true, 0, false, 0, false, 0, ""},         {"#", true, -1, false, 0, false, 0, ""},
        {"9223372036854775806", true, 9223372036854775806L, true, LONG_MAX, false, 0, ":"},
    };
    for (const Expected& e : accepted) {
        INFO("operation [" << e.text << "]");
        SUBSET subset = make({e.text});
        REQUIRE(parseOperation(&subset) == 0);
        CHECK(subset.isindex[0]);
        CHECK(subset.lbindex[0].init == e.lower_set);
        CHECK(subset.lbindex[0].value == e.lower);
        CHECK(subset.ubindex[0].init == e.upper_set);
        CHECK(subset.ubindex[0].value == e.upper);
        CHECK(subset.stride[0].init == e.stride_set);
        CHECK(subset.stride[0].value == e.stride);
        if (e.stored[0] != '\0') {
            CHECK(std::string(subset.operation[0]) == e.stored);
        }
    }
}
