// The arguments of a function in a request
#include <catch2/catch_test_macros.hpp>

#include <string>

#include <clientserver/initStructs.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/udaDiagnostics.h>

namespace {

struct Arguments {
    NAMEVALUELIST list = {};
    int count = 0;

    explicit Arguments(const std::string& text)
    {
        UDA_DIAGNOSTICS diag = {};
        count = udaNameValuePairs(&diag, text.c_str(), &list, 1);
    }

    ~Arguments() { freeNameValueList(&list); }

    std::string value_of(const std::string& name) const
    {
        for (int i = 0; i < list.pairCount; ++i) {
            if (name == list.nameValue[i].name) {
                return list.nameValue[i].value == nullptr ? "(none)" : list.nameValue[i].value;
            }
        }
        return "(not there)";
    }
};

} // namespace

TEST_CASE("The separator of a list of arguments", "[request-arguments]")
{
    const Arguments own("a='x;y';delimiter=';';b=2");
    CHECK(own.count == 3);
    CHECK(own.value_of("a") == "x;y");
    CHECK(own.value_of("delimiter") == ";");
    CHECK(own.value_of("b") == "2");

    const Arguments several("a='1,2,3', b=\"4,5\"");
    CHECK(several.count == 2);
    CHECK(several.value_of("a") == "1,2,3");
    CHECK(several.value_of("b") == "4,5");
}
