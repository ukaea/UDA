// The parser of the operations of a server-side subset (parseOperation.cpp), used for the subset function and for XML
// subset actions. Text it cannot convert is refused with an error: it never throws. Forms that work keep their result.
#include <catch2/catch_test_macros.hpp>

#include <climits>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <clientserver/initStructs.h>
#include <clientserver/udaErrors.h>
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

    // the largest index that has a successor, whatever the width of long
    const std::string largest = std::to_string(LONG_MAX - 1);
    SUBSET subset = make({largest});
    REQUIRE(parseOperation(&subset) == 0);
    CHECK(subset.lbindex[0].value == LONG_MAX - 1);
    CHECK(subset.ubindex[0].value == LONG_MAX);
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

// Text of an XML action is copied into fixed fields: the longest value that fits is accepted and unchanged, one more is
// refused with an error, and the fields next to it in the structure are as they were (a sanitizer does not see a write
// inside a structure).
namespace {

using Getter = std::function<std::string(const ACTIONS&)>;

struct FieldCase {
    std::string name;
    std::function<std::string(const std::vector<std::string>&)> body;   // the values of the fields, in order
    std::vector<Getter> fields;                                         // reads the same fields back
};

std::string text_of(const char* field) { return field; }

std::vector<FieldCase> field_cases()
{
    std::vector<FieldCase> cases;
    cases.push_back({"subset", [](const std::vector<std::string>& v) {
        return "<subset data=\"" + v[0] + "\" member=\"" + v[1] + "\" function=\"" + v[2] + "\" operation=\":\" bound=\"0\" dimid=\"0\"/>";
    }, {
        [](const ACTIONS& a) { return text_of(a.action[0].subset.data_signal); },
        [](const ACTIONS& a) { return text_of(a.action[0].subset.member); },
        [](const ACTIONS& a) { return text_of(a.action[0].subset.function); }}});
    cases.push_back({"composite", [](const std::vector<std::string>& v) {
        return "<composite data=\"" + v[0] + "\" file=\"" + v[1] + "\" format=\"" + v[2] + "\" error=\"" + v[3] + "\" aserror=\"" + v[4] + "\"/>";
    }, {
        [](const ACTIONS& a) { return text_of(a.action[0].composite.data_signal); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.file); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.format); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.error_signal); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.aserror_signal); }}});
    cases.push_back({"composite_dim", [](const std::vector<std::string>& v) {
        return "<composite><composite_dim dim=\"" + v[0] + "\" error=\"" + v[1] + "\" aserror=\"" + v[2] + "\" file=\"" + v[3] +
               "\" format=\"" + v[4] + "\"/></composite>";
    }, {
        [](const ACTIONS& a) { return text_of(a.action[0].composite.dimensions[0].dimcomposite.dim_signal); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.dimensions[0].dimcomposite.dim_error); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.dimensions[0].dimcomposite.dim_aserror); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.dimensions[0].dimcomposite.file); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.dimensions[0].dimcomposite.format); }}});
    cases.push_back({"composite_subset", [](const std::vector<std::string>& v) {
        return "<composite><subset data=\"" + v[0] + "\" member=\"" + v[1] + "\" function=\"" + v[2] + "\" operation=\":\" bound=\"0\" dimid=\"0\"/></composite>";
    }, {
        [](const ACTIONS& a) { return text_of(a.action[0].composite.subsets[0].data_signal); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.subsets[0].member); },
        [](const ACTIONS& a) { return text_of(a.action[0].composite.subsets[0].function); }}});
    cases.push_back({"documentation", [](const std::vector<std::string>& v) {
        return "<documentation><description>" + v[0] + "</description><label>" + v[1] + "</label><units>" + v[2] +
               "</units><dimension dimid=\"0\"><label>" + v[3] + "</label><units>" + v[4] + "</units></dimension></documentation>";
    }, {
        [](const ACTIONS& a) { return text_of(a.action[0].documentation.description); },
        [](const ACTIONS& a) { return text_of(a.action[0].documentation.label); },
        [](const ACTIONS& a) { return text_of(a.action[0].documentation.units); },
        [](const ACTIONS& a) { return text_of(a.action[0].documentation.dimensions[0].dimdocumentation.label); },
        [](const ACTIONS& a) { return text_of(a.action[0].documentation.dimensions[0].dimdocumentation.units); }}});
    cases.push_back({"calibration", [](const std::vector<std::string>& v) {
        return "<calibration target=\"" + v[0] + "\"><units>" + v[1] + "</units><dimension dimid=\"0\"><units>" + v[2] +
               "</units></dimension></calibration>";
    }, {
        [](const ACTIONS& a) { return text_of(a.action[0].calibration.target); },
        [](const ACTIONS& a) { return text_of(a.action[0].calibration.units); },
        [](const ACTIONS& a) { return text_of(a.action[0].calibration.dimensions[0].dimcalibration.units); }}});
    return cases;
}

} // namespace

TEST_CASE("text of an XML action fills its field up to the terminator, and no further", "[parse-operation][xml-fields]")
{
    for (const auto& c : field_cases()) {
        for (size_t target = 0; target < c.fields.size(); ++target) {
            for (size_t length : {size_t{1}, size_t{UDA_SXML_MAX_STRING - 1}}) {
                INFO(c.name << " field " << target << " of " << length << " characters");
                std::vector<std::string> values;
                for (size_t i = 0; i < c.fields.size(); ++i) {
                    values.push_back(i == target ? std::string(length, 'x') : "n" + std::to_string(i));
                }
                Parsed parsed = parse_document("<?xml version=\"1.0\"?><action><signal>" + c.body(values) + "</signal></action>");
                REQUIRE(parsed.rc == 0);
                for (size_t i = 0; i < c.fields.size(); ++i) {
                    CHECK(c.fields[i](parsed.actions) == values[i]);
                }
                freeActions(&parsed.actions);
            }
        }
    }
}

TEST_CASE("text of an XML action that does not fit its field is refused and the fields beside it are untouched", "[parse-operation][xml-fields]")
{
    for (const auto& c : field_cases()) {
        for (size_t target = 0; target < c.fields.size(); ++target) {
            for (size_t length : {size_t{UDA_SXML_MAX_STRING}, size_t{UDA_SXML_MAX_STRING + 1}, size_t{5000}}) {
                INFO(c.name << " field " << target << " of " << length << " characters");
                std::vector<std::string> values;
                for (size_t i = 0; i < c.fields.size(); ++i) {
                    values.push_back(i == target ? std::string(length, 'x') : "n" + std::to_string(i));
                }
                Parsed parsed = parse_document("<?xml version=\"1.0\"?><action><signal>" + c.body(values) + "</signal></action>");
                CHECK(parsed.rc == SIGNAL_ARG_TOO_LONG);
                if (parsed.actions.action != nullptr && parsed.actions.nactions > 0) {
                    // what was parsed before the value that did not fit is as given; the field itself is empty
                    for (size_t i = 0; i < c.fields.size(); ++i) {
                        if (i == target) {
                            CHECK(c.fields[i](parsed.actions).empty());
                        } else if (i < target) {
                            CHECK(c.fields[i](parsed.actions) == values[i]);
                        }
                    }
                }
                freeActions(&parsed.actions);
            }
        }
    }
}

TEST_CASE("an error model with an empty list of parameters has no parameters", "[parse-operation][xml-params]")
{
    for (const auto& c : std::vector<std::pair<std::string, int>>{
             {"<params/>", 0}, {"<params></params>", 0}, {"<params>  </params>", 0}, {"", 0}, {"<params>0.5 2</params>", 2}}) {
        CAPTURE(c.first);
        Parsed parsed = parse_document("<?xml version=\"1.0\"?><action><signal><errormodel id=\"1\" model=\"1\">" + c.first +
                                       "<dimension dimid=\"0\" model=\"1\">" + c.first + "</dimension></errormodel></signal></action>");
        REQUIRE(parsed.rc == 0);
        REQUIRE(parsed.actions.nactions == 1);
        const ERRORMODEL& model = parsed.actions.action[0].errormodel;
        CHECK(model.param_n == c.second);
        REQUIRE(model.ndimensions == 1);
        CHECK(model.dimensions[0].dimerrormodel.param_n == c.second);
        if (c.second == 2) {
            CHECK(model.params[1] == 2.0f);
            CHECK(model.dimensions[0].dimerrormodel.params[0] == 0.5f);
        }
        freeActions(&parsed.actions);
    }
}
