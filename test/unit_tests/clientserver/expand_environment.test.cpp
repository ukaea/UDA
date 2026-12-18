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
#include <clientserver/udaErrors.h>
#include <clientserver/udaDiagnostics.h>

#include "expand_environment_cases.h"

namespace fs = std::filesystem;

namespace {

// Sets the table's variables for one test and restores the environment after it
struct TableEnvironment
{
    TableEnvironment()
    {
        for (const auto& entry : expand_test_environment) {
            setenv(entry[0], entry[1], 1);
        }
        unsetenv(expand_test_unset);
    }
    ~TableEnvironment()
    {
        for (const auto& entry : expand_test_environment) {
            unsetenv(entry[0]);
        }
    }
};

std::string expand(const std::string& input)
{
    char path[STRING_LENGTH];
    REQUIRE(input.size() < sizeof(path));
    std::strcpy(path, input.c_str());
    udaExpandEnvironmentVariables(nullptr, path);
    return path;
}

} // namespace

TEST_CASE("Environment variables in a path expand as they did in 2.9.3", "[expand-environment]")
{
    TableEnvironment environment;
    for (const auto& test : unchanged_cases) {
        INFO(test.label << ": [" << test.input << "]");
        CHECK(expand(test.input) == test.expected);
    }
}

TEST_CASE("A path that is an existing directory is replaced by its resolved name", "[expand-environment]")
{
    // The one input that is not expanded as a variable: a directory whose name contains a '$'
    std::string pattern = (fs::temp_directory_path() / "uda-expand-$dir-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    const std::string resolved = fs::canonical(pattern).string();
    CHECK(expand(pattern) == resolved);
    fs::remove(pattern);
}

TEST_CASE("Shapes that were wrong or crashed in 2.9.3 give the obvious result", "[expand-environment]")
{
    TableEnvironment environment;
    for (const auto& test : corrected_cases) {
        INFO(test.label << ": [" << test.input << "]");
        CHECK(expand(test.input) == test.expected);
    }
}

namespace {

// The buffer is exactly capacity bytes on the heap, so a sanitizer sees any write past it
struct ExactBuffer
{
    ExactBuffer(size_t capacity, const std::string& text) : size(capacity), data(new char[capacity])
    {
        REQUIRE(text.size() < capacity);
        std::memcpy(data.get(), text.c_str(), text.size() + 1);
    }
    size_t size;
    std::unique_ptr<char[]> data;
};

struct Outcome
{
    int rc;
    std::string path;
    UDA_ERROR_STACK errors;
};

Outcome expand_bounded(const std::string& input, size_t capacity)
{
    ExactBuffer buffer(capacity, input);
    Outcome outcome = {};
    UDA_DIAGNOSTICS diag = {};
    diag.error_function = udaErrorStackSink;
    diag.error_context = &outcome.errors;
    outcome.rc = udaExpandEnvironmentVariablesBounded(&diag, buffer.data.get(), capacity);
    outcome.path = buffer.data.get();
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

TEST_CASE("An expanded path is accepted up to the size of the buffer and refused beyond it", "[expand-environment]")
{
    TableEnvironment environment;
    const std::string prefix = "$Q/";    // expands to /data/root/ (11 characters)
    const size_t expanded_prefix = std::string("/data/root/").size();

    SECTION("exactly at the limit")
    {
        const std::string tail(LIMIT - 1 - expanded_prefix, 't');
        const auto outcome = expand_bounded(prefix + tail, LIMIT);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == "/data/root/" + tail);
        CHECK(outcome.path.size() == LIMIT - 1);
    }
    SECTION("one under the limit")
    {
        const std::string tail(LIMIT - 2 - expanded_prefix, 't');
        const auto outcome = expand_bounded(prefix + tail, LIMIT);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == "/data/root/" + tail);
    }
    SECTION("one over the limit is an error and the path is left as it was")
    {
        const std::string tail(LIMIT - expanded_prefix, 't');
        const auto outcome = expand_bounded(prefix + tail, LIMIT);
        CHECK(outcome.rc == SOURCE_ARG_TOO_LONG);
        CHECK(outcome.path == prefix + tail);
        REQUIRE(outcome.errors.nerrors == 1);
        CHECK(outcome.errors.idamerror[0].code == SOURCE_ARG_TOO_LONG);
    }
    SECTION("the error text does not contain the expanded path")
    {
        const std::string tail(LIMIT - 4, 't');
        const auto outcome = expand_bounded(prefix + tail, LIMIT);
        REQUIRE(outcome.rc == SOURCE_ARG_TOO_LONG);
        const std::string message = outcome.errors.idamerror[0].msg;
        CHECK(message.find("/data/root") == std::string::npos);
        CHECK(message.find(tail.substr(0, 20)) == std::string::npos);
    }
    SECTION("a short buffer")
    {
        CHECK(expand_bounded("$Q/x", 13).rc == 0);          // /data/root/x is 12 characters
        CHECK(expand_bounded("$Q/x", 13).path == "/data/root/x");
        CHECK(expand_bounded("$Q/xy", 14).path == "/data/root/xy");
        const auto outcome = expand_bounded("$Q/xy", 13);   // 13 characters need 14 bytes
        CHECK(outcome.rc == SOURCE_ARG_TOO_LONG);
        CHECK(outcome.path == "$Q/xy");
    }
}

TEST_CASE("Long inputs", "[expand-environment]")
{
    TableEnvironment environment;

    SECTION("a path of the longest size with no variable is untouched")
    {
        const std::string path(LIMIT - 1, 'p');
        const auto outcome = expand_bounded(path, LIMIT);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == path);
    }
    SECTION("a path of the longest size with a '$' that names nothing is untouched")
    {
        const std::string path = "/" + std::string(LIMIT - 7, 'p') + "/$XYZ";
        REQUIRE(path.size() == LIMIT - 1);
        const auto outcome = expand_bounded(path, LIMIT);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == path);
    }
    SECTION("a path of the longest size that starts with a variable")
    {
        const std::string path = "$UDA_EXPTEST_ABS/" + std::string(LIMIT - 1 - 17, 'p');
        REQUIRE(path.size() == LIMIT - 1);
        const auto outcome = expand_bounded(path, LIMIT);   // expands to a shorter path
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == "/data/root/" + std::string(LIMIT - 1 - 17, 'p'));
    }
    SECTION("a variable whose name is as long as the buffer allows")
    {
        const std::string name(LIMIT - 2, 'N');
        const auto outcome = expand_bounded("$" + name, LIMIT);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == "$" + name);
    }
    SECTION("a string with no terminator inside the buffer is refused, not read past")
    {
        std::unique_ptr<char[]> data(new char[LIMIT]);
        std::memset(data.get(), 'x', LIMIT);
        data[0] = '$';
        UDA_DIAGNOSTICS diag = {};
        CHECK(udaExpandEnvironmentVariablesBounded(&diag, data.get(), LIMIT) == SOURCE_ARG_TOO_LONG);
    }
    SECTION("a variable with a value as long as the buffer")
    {
        LongValue value(LIMIT);
        const auto outcome = expand_bounded("/$UDA_EXPTEST_LONG", LIMIT);   // 1 + 1024 characters
        CHECK(outcome.rc == SOURCE_ARG_TOO_LONG);
        CHECK(outcome.path == "/$UDA_EXPTEST_LONG");
    }
    SECTION("a variable with a very long value")
    {
        LongValue value(100000);
        const auto outcome = expand_bounded("$UDA_EXPTEST_LONG/x", LIMIT);
        CHECK(outcome.rc == SOURCE_ARG_TOO_LONG);
        CHECK(outcome.path == "$UDA_EXPTEST_LONG/x");
    }
    SECTION("a long value that fits exactly")
    {
        LongValue value(LIMIT - 4);    // "/" + value is made absolute, then "/x": 1023 characters
        const auto outcome = expand_bounded("$UDA_EXPTEST_LONG/x", LIMIT);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == "/" + value.value + "/x");
        CHECK(outcome.path.size() == LIMIT - 1);
    }
    SECTION("the same variable many times")
    {
        LongValue value(300);
        const std::string path = "/$UDA_EXPTEST_LONG/$UDA_EXPTEST_LONG/$UDA_EXPTEST_LONG/$UDA_EXPTEST_LONG";
        const auto outcome = expand_bounded(path, LIMIT);   // 4 * 301 characters
        CHECK(outcome.rc == SOURCE_ARG_TOO_LONG);
        CHECK(outcome.path == path);
        CHECK(expand_bounded(path.substr(0, path.size() - 19), LIMIT).rc == 0);   // 3 * 301
    }
    SECTION("the legacy form with no result leaves a path that does not fit as it was")
    {
        LongValue value(LIMIT);
        ExactBuffer buffer(LIMIT, "$UDA_EXPTEST_LONG/x");
        udaExpandEnvironmentVariables(nullptr, buffer.data.get());
        CHECK(std::string(buffer.data.get()) == "$UDA_EXPTEST_LONG/x");
    }
}

TEST_CASE("Malformed paths are returned as written and do not crash", "[expand-environment]")
{
    TableEnvironment environment;
    for (const char* input : {"$", "$$", "/$", "$/", "//$$//", "/a/$/", "$ ", "$\t", "$-/x", "/a/$ /x", "$.", "/$/$/$"}) {
        INFO("[" << input << "]");
        const auto outcome = expand_bounded(input, std::strlen(input) + 1);
        CHECK(outcome.rc == 0);
        CHECK(outcome.path == input);
    }
}

TEST_CASE("The working directory is kept when the path is a directory", "[expand-environment]")
{
    // A symbolic link to a directory with a longer name: the link is what the client sent, the resolved name is longer
    std::string pattern = (fs::temp_directory_path() / "uda-expand-real-directory-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    const fs::path link = fs::temp_directory_path() / ("uda-expand-$l-" + std::to_string(getpid()));
    fs::create_directory_symlink(pattern, link);
    const std::string resolved = fs::canonical(pattern).string();
    const std::string before = fs::current_path().string();
    REQUIRE(resolved.size() > link.string().size() + 1);

    CHECK(expand_bounded(link.string(), LIMIT).path == resolved);
    CHECK(fs::current_path().string() == before);

    const auto too_small = expand_bounded(link.string(), link.string().size() + 1);   // the resolved name does not fit
    CHECK(too_small.rc == SOURCE_ARG_TOO_LONG);
    CHECK(too_small.path == link.string());
    CHECK(fs::current_path().string() == before);

    fs::remove(link);
    fs::remove(pattern);
}
