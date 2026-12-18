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
#include <clientserver/udaErrors.h>
#include <plugins/pluginStructs.h>

namespace {

constexpr int CANARY = 0x5a5a5a5a;

struct Builder {
    std::unique_ptr<REQUEST_DATA> request{new REQUEST_DATA()};   // zeroed: initRequestData leaves api_delim as it was
    ENVIRONMENT environment = {};
    PLUGINLIST plugins = {};
    UDA_ERROR_STACK errors = {};
    UDA_DIAGNOSTICS diag = {};

    ~Builder() { freeNameValueList(&request->nameValueList); }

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

    // A function library named LIB is registered
    std::vector<PLUGIN_DATA> library{1};

    void register_library()
    {
        std::memset(library.data(), 0, sizeof(PLUGIN_DATA));
        std::strcpy(library[0].format, "LIB");
        library[0].plugin_class = UDA_PLUGIN_CLASS_FUNCTION;
        library[0].request = 1000;
        plugins.count = 1;
        plugins.mcount = 1;
        plugins.plugin = library.data();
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

TEST_CASE("a function name fills its field up to its terminator, and no further", "[request-limits]")
{
    for (size_t length : {size_t{5}, size_t{STRING_LENGTH - 1}}) {
        INFO("function name of " << length);
        Builder builder;
        builder.register_library();
        REQUIRE(builder.build("LIB::" + std::string(length, 'f') + "(a=1)") == 0);
        CHECK(std::string(builder.request->function) == std::string(length, 'f'));
        CHECK(builder.request->put == CANARY);
    }
}

TEST_CASE("a function name that does not fit its field is refused and the fields after it are untouched", "[request-limits]")
{
    for (size_t length : {size_t{STRING_LENGTH}, size_t{STRING_LENGTH + 10}, size_t{5000}}) {
        INFO("function name of " << length);
        Builder builder;
        builder.register_library();
        CHECK(builder.build("LIB::" + std::string(length, 'f') + "(a=1)") == SIGNAL_ARG_TOO_LONG);
        CHECK(std::string(builder.request->api_delim) == "::");
        REQUIRE(builder.errors.nerrors > 0);
        CHECK(builder.errors.idamerror[0].code == SIGNAL_ARG_TOO_LONG);
        CHECK(builder.request->put == CANARY);
    }
}

TEST_CASE("a source that does not fit once a registered device name is replaced is refused", "[request-limits]")
{
    // DEV is a device whose data is served by the protocol PROTO on a host: the source becomes PROTO::host/<rest>
    std::vector<PLUGIN_DATA> list(2);
    std::memset(list.data(), 0, list.size() * sizeof(PLUGIN_DATA));
    std::strcpy(list[0].format, "DEV");
    list[0].plugin_class = UDA_PLUGIN_CLASS_DEVICE;
    std::strcpy(list[0].deviceProtocol, "PROTO");
    std::strcpy(list[0].deviceHost, "host.example");
    std::strcpy(list[1].format, "PROTO");
    list[1].plugin_class = UDA_PLUGIN_CLASS_SERVER;

    for (size_t length : {size_t{10}, size_t{STRING_LENGTH - 40}, size_t{STRING_LENGTH - 6}}) {
        INFO("rest of the source " << length);
        Builder builder;
        builder.plugins.count = 2;
        builder.plugins.mcount = 2;
        builder.plugins.plugin = list.data();
        const int rc = builder.build("signal", "DEV::" + std::string(length, 'x'));
        const size_t grown = std::strlen("PROTO::host.example/") + length;
        // What follows a source that fits depends on the host (the file format test), so only the refusal is checked
        bool refused_for_length = false;
        for (unsigned i = 0; i < builder.errors.nerrors; ++i) {
            INFO("error " << i << ": " << builder.errors.idamerror[i].msg);
            refused_for_length = refused_for_length || std::strstr(builder.errors.idamerror[i].msg, "too long after") != nullptr;
        }
        INFO("rc " << rc << ", request " << builder.request->request << ", source [" << builder.request->source << "]");
        CHECK(refused_for_length == (grown >= STRING_LENGTH));
        if (grown >= STRING_LENGTH) {
            CHECK(rc != 0);
        }
        CHECK(builder.request->put == CANARY);
        CHECK(std::strlen(builder.request->source) < STRING_LENGTH);
    }
}

namespace {

struct Pairs {
    int count;
    std::vector<std::pair<std::string, std::string>> items;
    explicit Pairs(const std::string& text, unsigned short strip = 1)
    {
        UDA_DIAGNOSTICS diag = {};
        NAMEVALUELIST list = {};
        // exact-size heap copy, so that a read before or after the text is seen by a sanitizer
        std::unique_ptr<char[]> exact(new char[text.size() + 1]);
        std::memcpy(exact.get(), text.c_str(), text.size() + 1);
        count = udaNameValuePairs(&diag, exact.get(), &list, strip);
        for (int i = 0; i < list.pairCount; ++i) {
            items.emplace_back(list.nameValue[i].name ? list.nameValue[i].name : "",
                               list.nameValue[i].value ? list.nameValue[i].value : "");
        }
        freeNameValueList(&list);
    }
};

} // namespace

TEST_CASE("a name-value pair with an empty or one-character name or value is read without touching the bytes around it",
          "[request-limits]")
{
    using Items = std::vector<std::pair<std::string, std::string>>;
    CHECK(Pairs("a=,b=2").items == Items{{"a", ""}, {"b", "2"}});
    CHECK(Pairs("a= ,b=2").items == Items{{"a", ""}, {"b", "2"}});
    CHECK(Pairs("a=1,=2").items == Items{{"a", "1"}, {"", "2"}});
    CHECK(Pairs("a=1,  =2").items == Items{{"a", "1"}, {"", "2"}});
    CHECK(Pairs("a='',b=\"\"").items == Items{{"a", ""}, {"b", ""}});
    CHECK(Pairs("a=x,b=y").items == Items{{"a", "x"}, {"b", "y"}});
    CHECK(Pairs("a=),b=2").items == Items{{"a", ""}, {"b", "2"}});
    CHECK(Pairs("a=1,b=(2)").items == Items{{"a", "1"}, {"b", "(2)"}});
    CHECK(Pairs("a=1,/flag").items == Items{{"a", "1"}, {"flag", "true"}});
    CHECK(Pairs("a=1,/").items == Items{{"a", "1"}, {"", "true"}});
    CHECK(Pairs("a=1,,b=2").items.size() == 3);
}

TEST_CASE("a delimiter declaration preceded only by blanks does not read before the text", "[request-limits]")
{
    Pairs pairs(" delimiter=';' a=1;b=2");
    CHECK(pairs.count != 0);
    CHECK(Pairs("delimiter=3,a=1").items.size() == 2);     // a pair named delimiter that declares nothing
}

namespace {

// The bounds a bracket subset gives, as text, for comparing two spellings of the same subset
std::string bounds_of(const std::string& subset)
{
    Builder builder;
    REQUIRE(builder.build("signal" + subset) == 0);
    const SUBSET& s = builder.request->datasubset;
    std::string text = "n=" + std::to_string(s.nbound);
    for (int i = 0; i < s.nbound; ++i) {
        auto show = [](const OPTIONAL_LONG& v) { return v.init ? std::to_string(v.value) : std::string("-"); };
        text += " [" + show(s.lbindex[i]) + ":" + show(s.ubindex[i]) + ":" + show(s.stride[i]) + "]";
    }
    return text;
}

} // namespace

TEST_CASE("a component * selects the whole dimension, as an empty range does", "[request-limits][star]")
{
    CHECK(bounds_of("[*]") == "n=1 [-:-:-]");
    CHECK(bounds_of("[*]") == bounds_of("[:]"));
    CHECK(bounds_of(" [ * ] ") == bounds_of("[:]"));
    CHECK(bounds_of("[*,3]") == bounds_of("[:,3]"));
    CHECK(bounds_of("[2:5,*]") == bounds_of("[2:5,:]"));
    CHECK(bounds_of("[*,*]") == bounds_of("[:,:]"));
    CHECK(bounds_of("[*][3]") == bounds_of("[:][3]"));
    // inside a range, * is a bound that is not given
    CHECK(bounds_of("[*:5]") == bounds_of("[:5]"));
    CHECK(bounds_of("[2:*]") == bounds_of("[2:]"));
    CHECK(bounds_of("[*:*:2]") == bounds_of("[::2]"));
    CHECK(bounds_of("[2:*:3]") == bounds_of("[2::3]"));
    // single indices are as they were
    CHECK(bounds_of("[3]") == "n=1 [3:4:-]");
    CHECK(bounds_of("[0:10:3]") == "n=1 [0:10:3]");
}

TEST_CASE("a component * that is not a whole item is refused", "[request-limits][star]")
{
    for (const char* subset : {"[**]", "[*3]", "[3*]", "[* *]", "[*:*:*:*]"}) {
        INFO(subset);
        Builder builder;
        CHECK(builder.build(std::string("signal") + subset) != 0);
    }
}
