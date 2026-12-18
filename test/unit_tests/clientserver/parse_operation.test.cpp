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

namespace {

std::string repeated(const std::string& item, int count)
{
    std::string text;
    for (int i = 0; i < count; ++i) {
        text += (i ? "," : "") + item;
    }
    return text;
}

std::string subset_document(const std::string& operation, const std::string& bound, const std::string& dimid)
{
    return "<?xml version=\"1.0\"?><action><signal><subset data=\"S\" operation=\"" + operation + "\" bound=\"" + bound +
           "\" dimid=\"" + dimid + "\"/></signal></action>";
}

struct Parsed {
    int rc;
    ACTIONS actions;
};

Parsed parse_document(std::string xml)
{
    Parsed parsed = {};
    initActions(&parsed.actions);
    parsed.rc = parseDoc(xml.data(), &parsed.actions);
    return parsed;
}

} // namespace

TEST_CASE("an XML subset action with as many operations as there are dimensions at most is accepted", "[parse-operation][xml-lists]")
{
    Parsed parsed = parse_document(subset_document(repeated("0:1", UDA_MAX_DATA_RANK), repeated("0", UDA_MAX_DATA_RANK),
                                                   repeated("0", UDA_MAX_DATA_RANK)));
    REQUIRE(parsed.rc == 0);
    REQUIRE(parsed.actions.nactions == 1);
    CHECK(parsed.actions.action[0].subset.nbound == UDA_MAX_DATA_RANK);
    freeActions(&parsed.actions);
}

TEST_CASE("an XML subset action with more operations than the arrays hold is refused", "[parse-operation][xml-lists]")
{
    const int over = UDA_MAX_DATA_RANK + 1;
    const std::string ok_list = "0";
    const std::vector<std::vector<std::string>> cases = {
        {repeated("0:1", over), repeated("0", over), repeated("0", over)},
        {repeated("0:1", over), ok_list, ok_list},
        {repeated("0:1", 40), repeated("0", 40), repeated("0", 40)},
    };
    for (const auto& c : cases) {
        INFO("operations " << c[0].size() << " bound " << c[1].size() << " dimid " << c[2].size() << " characters");
        Parsed parsed = parse_document(subset_document(c[0], c[1], c[2]));
        CHECK(parsed.rc != 0);
        if (parsed.actions.action != nullptr && parsed.actions.nactions > 0) {
            // what follows the operations in the subset was not written to
            const SUBSET& subset = parsed.actions.action[0].subset;
            CHECK(subset.nbound <= UDA_MAX_DATA_RANK);
            for (int i = 0; i < UDA_MAX_DATA_RANK; ++i) {
                CHECK_FALSE(subset.isindex[i]);
            }
        }
        freeActions(&parsed.actions);
    }
}
