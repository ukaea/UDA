// The client replaces a path that is a symbolic link by the target of the link, if that is an absolute path (expand_path.cpp)
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include <unistd.h>

#include <clientserver/errorLog.h>
#include <clientserver/expand_path.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>

namespace fs = std::filesystem;

namespace {

class Directory
{
  public:
    Directory()
    {
        std::string name = (fs::canonical(fs::temp_directory_path()) / "uda-links-XXXXXX").string();
        REQUIRE(mkdtemp(name.data()) != nullptr);
        path_ = name;
    }
    ~Directory()
    {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    Directory(const Directory&) = delete;
    Directory& operator=(const Directory&) = delete;

    std::string operator/(const std::string& name) const { return (path_ / name).string(); }
    std::string link(const std::string& name, const std::string& target) const
    {
        fs::create_symlink(target, path_ / name);
        return *this / name;
    }

  private:
    fs::path path_;
};

std::string replaced(const std::string& path, int expected = 0)
{
    char buffer[STRING_LENGTH] = {};
    REQUIRE(path.size() < sizeof(buffer));
    strcpy(buffer, path.c_str());
    initUdaErrorStack();
    CHECK(linkReplacement(buffer) == expected);
    CHECK(udaNumErrors() == (expected == 0 ? 0 : 1));
    initUdaErrorStack();
    return buffer;
}

} // namespace

TEST_CASE("only a link with an absolute target replaces the path", "[path][link]")
{
    Directory dir;
    fs::create_directory(dir / "folder");

    CHECK(replaced(dir.link("absolute", "/data/file.nc")) == "/data/file.nc");
    CHECK(replaced(dir.link("to-folder", dir / "folder")) == dir / "folder");
    CHECK(replaced(dir.link("chain", dir / "absolute")) == dir / "absolute");    // one step only

    for (const std::string& same : {dir.link("relative", "folder"), dir / "folder", dir / "folder/", dir / "missing",
                                    dir / "missing/file", std::string()}) {
        CHECK(replaced(same) == same);
    }
}

TEST_CASE("the target of a link is cleaned as before", "[path][link]")
{
    Directory dir;
    CHECK(replaced(dir.link("spaces", "/data/file.nc  ")) == "/data/file.nc");
    CHECK(replaced(dir.link("inner", "/data/my file.nc")) == "/data/my file.nc");
    CHECK(replaced(dir.link("tab", "/data/a\tb")) == "/data/a b");
}

TEST_CASE("a link is resolved in a directory of any name", "[path][link]")
{
    Directory dir;
    for (const char* name : {"with space", "with (brackets)", "it's", "a -> b"}) {
        fs::create_directory(dir / name);
        CHECK(replaced(dir.link(std::string(name) + "/link", "/data/file.nc")) == "/data/file.nc");
        const std::string missing = dir / name + "/missing";
        CHECK(replaced(missing) == missing);
    }
}

TEST_CASE("a variable in the file name is used to find the link", "[path][link]")
{
    Directory dir;
    dir.link("link", "/data/file.nc");
    setenv("UDA_LINKTEST_NAME", "link", 1);
    setenv("UDA_LINKTEST_PART", "in", 1);
    setenv("UDA_LINKTEST_OTHER", "missing", 1);
    unsetenv("UDA_LINKTEST_UNSET");

    CHECK(replaced(dir / "$UDA_LINKTEST_NAME") == "/data/file.nc");
    CHECK(replaced(dir / "l$UDA_LINKTEST_PART-") == dir / "l$UDA_LINKTEST_PART-");
    // Not the link of another name: the path is left for the server, which may know the variable
    CHECK(replaced(dir / "link$UDA_LINKTEST_UNSET") == dir / "link$UDA_LINKTEST_UNSET");
    // One pass: what a value contains is taken as it is
    setenv("UDA_LINKTEST_NESTED", "$UDA_LINKTEST_NAME", 1);
    setenv("UDA_LINKTEST_WILD", "l*", 1);
    CHECK(replaced(dir / "$UDA_LINKTEST_NESTED") == dir / "$UDA_LINKTEST_NESTED");
    CHECK(replaced(dir / "$UDA_LINKTEST_WILD") == dir / "$UDA_LINKTEST_WILD");
    CHECK(replaced(dir / "$UDA_LINKTEST_OTHER") == dir / "$UDA_LINKTEST_OTHER");    // left for the server
    CHECK(replaced(dir / "link$") == dir / "link$");
}

TEST_CASE("a target that does not fit is refused, not cut", "[path][link]")
{
    Directory dir;
    const std::string fits = "/" + std::string(STRING_LENGTH - 2, 'x');
    CHECK(replaced(dir.link("fits", fits)) == fits);
    // macOS limits a target to 1023 characters, which always fit
    std::error_code too_long_here;
    fs::create_symlink(fits + "x", dir / "long", too_long_here);
    if (!too_long_here) {
        CHECK(replaced(dir / "long", SOURCE_ARG_TOO_LONG) == dir / "long");
    }
}
