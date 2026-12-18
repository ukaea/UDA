// Server-side expansion of $NAME in a request path (udaExpandEnvironmentVariablesBounded in makeRequestBlock.cpp).
//
// The first table holds the shapes that gave a usable path in 2.9.3 and must give the same path now; the second those that
// crashed or gave a different, unusable path.

// catch includes
#include <catch2/catch_test_macros.hpp>

// std includes
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

#include <unistd.h>

// uda includes
#include <clientserver/makeRequestBlock.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaDiagnostics.h>
#include <clientserver/udaErrors.h>

namespace fs = std::filesystem;

namespace {

// Set for the tests in this file (UDA_EXPTEST_UNSET is not):
//   ABS = /data/root   SLASH = /data/root/   REL = relative/dir   EMPTY = ""   N1_x2 = /n/one   ABS2 = /other
//   BRACE = /brace     Q = /data/root (a short name, for inputs that grow when expanded)
const char* const test_environment[][2] = {
    {"UDA_EXPTEST_ABS", "/data/root"}, {"UDA_EXPTEST_SLASH", "/data/root/"}, {"UDA_EXPTEST_REL", "relative/dir"},
    {"UDA_EXPTEST_EMPTY", ""},         {"UDA_EXPTEST_N1_x2", "/n/one"},      {"UDA_EXPTEST_ABS2", "/other"},
    {"UDA_EXPTEST_BRACE", "/brace"},   {"Q", "/data/root"},
};

struct Case {
    const char* label;
    const char* input;
    const char* expected;
};

const Case unchanged_cases[] = {
    {"download path, variable at the start", "$UDA_EXPTEST_ABS/30420/my_data.nc", "/data/root/30420/my_data.nc"},
    {"variable alone", "$UDA_EXPTEST_ABS", "/data/root"},
    {"variable then a slash", "$UDA_EXPTEST_ABS/", "/data/root/"},
    {"value ends with a slash", "$UDA_EXPTEST_SLASH/x.nc", "/data/root//x.nc"},
    {"relative value is made absolute", "$UDA_EXPTEST_REL/x", "/relative/dir/x"},
    {"empty value", "$UDA_EXPTEST_EMPTY/x", "//x"},
    {"digits and underscores in the name", "$UDA_EXPTEST_N1_x2/f.nc", "/n/one/f.nc"},
    {"no variable", "/plain/path/file.nc", "/plain/path/file.nc"},
    {"empty path", "", ""},
    {"absolute value in the middle", "/mnt/$UDA_EXPTEST_ABS/x.nc", "/mnt/data/root/x.nc"},
    {"absolute value in the middle, nothing after the slash", "/mnt/$UDA_EXPTEST_ABS/", "/mnt/data/root/"},
    {"absolute value glued to text", "/mnt$UDA_EXPTEST_ABS/x", "/mntdata/root/x"},
    {"absolute value glued to a name", "/mnt/x$UDA_EXPTEST_ABS/y", "/mnt/xdata/root/y"},
};

const Case corrected_cases[] = {
    // name kept in 2.9.3: /mnt/UDA_EXPTEST_RELrelative/dir/x
    {"relative value in the middle", "/mnt/$UDA_EXPTEST_REL/x", "/mnt/relative/dir/x"},
    // name kept: /mnt/UDA_EXPTEST_EMPTY/x
    {"empty value in the middle", "/mnt/$UDA_EXPTEST_EMPTY/x", "/mnt//x"},
    // '$' dropped and name kept (a path relative to the server's directory): UDA_EXPTEST_UNSET/x
    {"unset variable at the start", "$UDA_EXPTEST_UNSET/x", "$UDA_EXPTEST_UNSET/x"},
    {"unset variable alone", "$UDA_EXPTEST_UNSET", "$UDA_EXPTEST_UNSET"},
    {"unset variable in the middle", "/mnt/$UDA_EXPTEST_UNSET/x", "/mnt/$UDA_EXPTEST_UNSET/x"},
    // crashed in 2.9.3 when nothing followed the name
    {"variable at the end of a longer path", "/mnt/$UDA_EXPTEST_ABS", "/mnt/data/root"},
    {"unset variable at the end of a longer path", "/mnt/$UDA_EXPTEST_UNSET", "/mnt/$UDA_EXPTEST_UNSET"},
    {"dollar at the end of a longer path", "/mnt/$", "/mnt/$"},
    // 2.9.3: an empty result, /x and /mnt//x
    {"dollar alone", "$", "$"},
    {"dollar before a slash", "$/x", "$/x"},
    {"dollar before a slash in the middle", "/mnt/$/x", "/mnt/$/x"},
    // 2.9.3 expanded the first variable only
    {"two variables at the start", "$UDA_EXPTEST_ABS/$UDA_EXPTEST_ABS2/x", "/data/root/other/x"},
    {"two variables in the middle", "/mnt/$UDA_EXPTEST_ABS/$UDA_EXPTEST_ABS2/x", "/mnt/data/root/other/x"},
    {"a variable then an unset one", "/mnt/$UDA_EXPTEST_ABS/$UDA_EXPTEST_UNSET/x", "/mnt/data/root/$UDA_EXPTEST_UNSET/x"},
    // not a form of variable: 2.9.3 gave {UDA_EXPTEST_BRACE}/x
    {"braces", "${UDA_EXPTEST_BRACE}/x", "${UDA_EXPTEST_BRACE}/x"},
    // the name runs to the next slash, as in 2.9.3: these name no variable
    {"name followed by an extension", "$UDA_EXPTEST_ABS.nc", "$UDA_EXPTEST_ABS.nc"},
    {"two names with no slash between", "$UDA_EXPTEST_ABS$UDA_EXPTEST_ABS2/x", "$UDA_EXPTEST_ABS$UDA_EXPTEST_ABS2/x"},
    {"two dollars", "$$UDA_EXPTEST_ABS/x", "$$UDA_EXPTEST_ABS/x"},
};

struct TableEnvironment
{
    TableEnvironment()
    {
        for (const auto& entry : test_environment) {
            setenv(entry[0], entry[1], 1);
        }
        unsetenv("UDA_EXPTEST_UNSET");
    }
    ~TableEnvironment()
    {
        for (const auto& entry : test_environment) {
            unsetenv(entry[0]);
        }
    }
};

// The buffer is exactly capacity bytes on the heap, so a sanitizer sees any write past it
struct Outcome
{
    int rc;
    std::string path;
    UDA_ERROR_STACK errors;
};

Outcome expand(const std::string& input, size_t capacity = STRING_LENGTH)
{
    REQUIRE(input.size() < capacity);
    std::unique_ptr<char[]> buffer(new char[capacity]);
    std::memcpy(buffer.get(), input.c_str(), input.size() + 1);
    Outcome outcome = {};
    UDA_DIAGNOSTICS diag = {};
    diag.error_function = udaErrorStackSink;
    diag.error_context = &outcome.errors;
    outcome.rc = udaExpandEnvironmentVariablesBounded(&diag, buffer.get(), capacity);
    outcome.path = buffer.get();
    return outcome;
}

constexpr size_t LIMIT = STRING_LENGTH;

struct LongValue
{
    explicit LongValue(size_t length) : value(length, 'v') { setenv("UDA_EXPTEST_LONG", value.c_str(), 1); }
    ~LongValue() { unsetenv("UDA_EXPTEST_LONG"); }
    std::string value;
};

} // namespace

TEST_CASE("Paths that expanded to a usable path in 2.9.3 expand to the same path", "[expand-environment]")
{
    TableEnvironment environment;
    for (const auto& test : unchanged_cases) {
        INFO(test.label << ": [" << test.input << "]");
        const auto outcome = expand(test.input);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == test.expected);
    }
}

TEST_CASE("Shapes that crashed or gave an unusable path in 2.9.3 give the obvious result", "[expand-environment]")
{
    TableEnvironment environment;
    for (const auto& test : corrected_cases) {
        INFO(test.label << ": [" << test.input << "]");
        const auto outcome = expand(test.input);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == test.expected);
    }
}

TEST_CASE("Malformed paths are returned as written", "[expand-environment]")
{
    TableEnvironment environment;
    for (const char* input : {"$", "$$", "/$", "$/", "//$$//", "/a/$/", "$ ", "$-/x", "/a/$ /x", "$.", "/$/$/$"}) {
        INFO("[" << input << "]");
        const auto outcome = expand(input, std::strlen(input) + 1);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == input);
    }
}

TEST_CASE("A result of exactly the longest size is accepted and one more is refused", "[expand-environment]")
{
    TableEnvironment environment;
    const std::string prefix = "$Q/";    // expands to /data/root/ (11 characters)
    const size_t expanded_prefix = 11;

    const std::string fits(LIMIT - 1 - expanded_prefix, 't');
    auto outcome = expand(prefix + fits);
    CHECK(outcome.rc == 0);
    CHECK(outcome.path == "/data/root/" + fits);

    const std::string too_long(LIMIT - expanded_prefix, 't');
    outcome = expand(prefix + too_long);
    CHECK(outcome.rc == SOURCE_ARG_TOO_LONG);
    CHECK(outcome.path == prefix + too_long);    // left as it was, not cut short
    REQUIRE(outcome.errors.nerrors == 1);
    CHECK(outcome.errors.idamerror[0].code == SOURCE_ARG_TOO_LONG);
    const std::string message = outcome.errors.idamerror[0].msg;
    CHECK(message.find("/data/root") == std::string::npos);    // the error does not carry the expanded path
    CHECK(message.find("tttt") == std::string::npos);
}

TEST_CASE("A variable with a very long value is refused", "[expand-environment]")
{
    LongValue value(100000);
    const auto outcome = expand("$UDA_EXPTEST_LONG/x");
    CHECK(outcome.rc == SOURCE_ARG_TOO_LONG);
    CHECK(outcome.path == "$UDA_EXPTEST_LONG/x");
    CHECK(outcome.errors.nerrors == 1);
}

TEST_CASE("A string with no terminator inside the buffer is refused, not read past", "[expand-environment]")
{
    std::unique_ptr<char[]> data(new char[LIMIT]);
    std::memset(data.get(), 'x', LIMIT);
    data[0] = '$';
    UDA_DIAGNOSTICS diag = {};
    CHECK(udaExpandEnvironmentVariablesBounded(&diag, data.get(), LIMIT) == SOURCE_ARG_TOO_LONG);
}

TEST_CASE("The form with no result leaves a path that does not fit as it was, and raises no error without a '$'",
          "[expand-environment]")
{
    UDA_ERROR_STACK errors = {};
    UDA_DIAGNOSTICS diag = {};
    diag.error_function = udaErrorStackSink;
    diag.error_context = &errors;

    LongValue value(LIMIT);
    std::unique_ptr<char[]> buffer(new char[LIMIT]);
    std::strcpy(buffer.get(), "$UDA_EXPTEST_LONG/x");
    udaExpandEnvironmentVariables(&diag, buffer.get());
    CHECK(std::string(buffer.get()) == "$UDA_EXPTEST_LONG/x");

    // a path with no '$' is not looked at, whatever its length or the size of the buffer
    errors = {};
    std::unique_ptr<char[]> large(new char[3000]);
    std::memset(large.get(), 'p', 2999);
    large[2999] = '\0';
    udaExpandEnvironmentVariables(&diag, large.get());
    CHECK(errors.nerrors == 0);
    CHECK(std::strlen(large.get()) == 2999);
}

TEST_CASE("A path that is an existing directory is replaced by its resolved name", "[expand-environment]")
{
    // A symbolic link to a directory with a longer name: the link is what the client sent, the resolved name is longer
    std::string pattern = (fs::temp_directory_path() / "uda-expand-real-directory-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    const fs::path link = fs::temp_directory_path() / ("uda-expand-$l-" + std::to_string(getpid()));
    fs::create_directory_symlink(pattern, link);
    const std::string resolved = fs::canonical(pattern).string();
    const std::string before = fs::current_path().string();
    REQUIRE(resolved.size() > link.string().size() + 1);

    CHECK(expand(link.string()).path == resolved);
    CHECK(fs::current_path().string() == before);

    const auto too_small = expand(link.string(), link.string().size() + 1);    // the resolved name does not fit
    CHECK(too_small.rc == SOURCE_ARG_TOO_LONG);
    CHECK(too_small.path == link.string());
    CHECK(fs::current_path().string() == before);

    fs::remove(link);
    fs::remove(pattern);
}
