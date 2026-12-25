// Replacement of the start of a file path by the server's or client's configuration (pathReplacement in expand_path.cpp).
// The path is an array of STRING_LENGTH characters. Run with AddressSanitizer to see each access outside it.

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <memory>
#include <string>

#include <clientserver/errorLog.h>
#include <clientserver/expand_path.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>

namespace {

struct Replaced {
    int err;
    std::string path;
};

Replaced replace(const std::string& targets, const std::string& substitutes, const std::string& path)
{
    auto environment = std::make_unique<ENVIRONMENT>();
    REQUIRE(targets.size() < sizeof(environment->private_path_target));
    REQUIRE(substitutes.size() < sizeof(environment->private_path_substitute));
    std::strcpy(environment->private_path_target, targets.c_str());
    std::strcpy(environment->private_path_substitute, substitutes.c_str());

    std::unique_ptr<char[]> array(new char[STRING_LENGTH]);
    REQUIRE(path.size() < STRING_LENGTH);
    std::memset(array.get(), 'x', STRING_LENGTH);       // what an earlier, longer path left behind
    std::strcpy(array.get(), path.c_str());
    const int err = pathReplacement(array.get(), environment.get());
    closeUdaError();
    return {err, std::string(array.get(), strnlen(array.get(), STRING_LENGTH))};
}

} // namespace

TEST_CASE("the start of a path is replaced", "[path_replacement]")
{
    const struct { const char* targets; const char* substitutes; const char* path; const char* expected; } cases[] = {
        {"", "", "/a/b", "/a/b"},
        {"/a/b", "/c", "/a/b", "/c"},
        {"/a/b", "/c", "/a/b/d", "/a/b/d"},
        {"/x,/a/b", "/y,/c", "/a/b", "/c"},
        {"*", "/net/", "/a/b", "/net/a/b"},
        {"*", "/net/", "a/b", "/net/b"},
        {"*", "/net/", "/", "/net/"},
        {"*", "", "/a/b", "a/b"},
        {"*", "*", "/a/b", "/a/b"},
        {"*", "*", "a/b", "/ab"},
        {"/x,*", "/y,*", "/a/b", "/*/a/b"},
        {"*", "/net/", "", ""},
    };
    for (const auto& item : cases) {
        CAPTURE(item.targets, item.substitutes, item.path);
        const Replaced replaced = replace(item.targets, item.substitutes, item.path);
        CHECK(replaced.err == 0);
        CHECK(replaced.path == item.expected);
    }
}

TEST_CASE("a path without a separator has nothing after the part that is replaced", "[path_replacement]")
{
    CHECK(replace("*", "/net", "file").path == "/net");
    CHECK(replace("*", "*", "file").path == "/file");
    CHECK(replace("*", "/net", std::string(STRING_LENGTH - 1, 'f')).path == "/net");
}

TEST_CASE("a path that does not fit once replaced is refused and stays as it was", "[path_replacement]")
{
    const std::string substitute = "/net/";
    const size_t most = STRING_LENGTH - 1 - substitute.size();
    const std::string fits = "/" + std::string(most, 'a');
    Replaced replaced = replace("*", substitute, fits);
    CHECK(replaced.err == 0);
    CHECK(replaced.path == substitute + std::string(most, 'a'));

    for (size_t more : {1, 4}) {
        CAPTURE(more);
        const std::string path = fits + std::string(more, 'a');
        replaced = replace("*", substitute, path);
        CHECK(replaced.err != 0);
        CHECK(replaced.path == path);
    }
    const std::string relative = "a/" + std::string(STRING_LENGTH - 3, 'b');
    CHECK(replace("*", "*", relative).path == "/a" + std::string(STRING_LENGTH - 3, 'b'));
    const std::string longest(STRING_LENGTH - 1, 'a');     // one more character, the separator in front
    replaced = replace("*", "*", longest);
    CHECK(replaced.err != 0);
    CHECK(replaced.path == longest);
}

TEST_CASE("a list of replacements that a wildcard cannot use is refused", "[path_replacement]")
{
    const Replaced replaced = replace("/x,/w,*", "/y,/z,*", "/a/b");
    CHECK(replaced.err != 0);
    CHECK(replaced.path == "/a/b");
}
