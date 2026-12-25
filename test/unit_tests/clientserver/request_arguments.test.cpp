// The arguments of a function in a request, and the values that its source gives for them (12345/x,y)
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include <clientserver/initStructs.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/nameValueSubstitution.h>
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

    int substitute(const std::string& given)
    {
        std::vector<char> text(given.c_str(), given.c_str() + given.size() + 1);
        return name_value_substitution(&list, text.data());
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

TEST_CASE("The values that the source gives", "[request-arguments]")
{
    SECTION("no argument asks for one")
    {
        Arguments arguments("a=1");
        CHECK(arguments.substitute("LATEST") == 0);
        CHECK(arguments.list.pairCount == 2);
        CHECK(arguments.value_of("a") == "1");
        CHECK(arguments.value_of("LATEST") == "LATEST");
    }
    SECTION("by number")
    {
        Arguments arguments("a=$2, b=$1");
        CHECK(arguments.substitute("x,y") == 0);
        CHECK(arguments.list.pairCount == 2);
        CHECK(arguments.value_of("a") == "y");
        CHECK(arguments.value_of("b") == "x");
    }
    SECTION("in their order")
    {
        Arguments arguments("a=$, b=$");
        CHECK(arguments.substitute("x,y") == 0);
        CHECK(arguments.list.pairCount == 2);
        CHECK(arguments.value_of("a") == "x");
        CHECK(arguments.value_of("b") == "y");
    }
    SECTION("by name")
    {
        Arguments arguments("a=$c");
        CHECK(arguments.substitute("c=3") == 0);
        CHECK(arguments.list.pairCount == 1);
        CHECK(arguments.value_of("a") == "3");
    }
    SECTION("more arguments")
    {
        Arguments arguments("a=1");
        CHECK(arguments.substitute("c=3,d") == 0);
        CHECK(arguments.list.pairCount == 3);
        CHECK(arguments.value_of("a") == "1");
        CHECK(arguments.value_of("c") == "3");
        CHECK(arguments.value_of("d") == "d");
    }
    SECTION("within other values")
    {
        Arguments arguments("a='x=$one', b='y=$two', d=3");
        CHECK(arguments.substitute("one=1, two=2") == 0);
        CHECK(arguments.value_of("a") == "x=1");
        CHECK(arguments.value_of("b") == "y=2");
        CHECK(arguments.value_of("d") == "3");
    }
    SECTION("one for two arguments")
    {
        Arguments arguments("a=$1, b=$1, c=$2");
        CHECK(arguments.substitute("x,y,z") == 0);
        CHECK(arguments.value_of("a") == "x");
        CHECK(arguments.value_of("b") == "x");
        CHECK(arguments.value_of("c") == "y");
        CHECK(arguments.value_of("z") == "z");
    }
    SECTION("a long one within another")
    {
        const std::string text(9000, 'v');
        Arguments arguments("a='x=$one', one=" + text);
        CHECK(arguments.substitute("c=3") == 0);
        CHECK(arguments.value_of("a") == "x=" + text);
    }
}
