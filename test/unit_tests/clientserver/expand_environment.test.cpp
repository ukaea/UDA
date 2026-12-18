// catch includes
#include <catch2/catch_test_macros.hpp>

// std includes
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include <unistd.h>

// uda includes
#include <clientserver/makeRequestBlock.h>
#include <clientserver/udaDefines.h>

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
