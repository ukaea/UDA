// UDA_LANDLOCK parsing in policy_from_environment: the accepted spellings, that an empty value is unset, and that
// anything else is an error rather than a fallback to the default (a typo must not leave a server unconfined).
// Runs on any platform: landlock_config.cpp does not call into the kernel.

#include <catch2/catch_test_macros.hpp>

#include <server/landlock.h>

#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

using uda::server::landlock::policy_from_environment;

namespace {

void clear_environment()
{
    for (const char* name : {"UDA_LANDLOCK", "UDA_LANDLOCK_READONLY_PATHS", "UDA_LANDLOCK_READWRITE_PATHS",
                             "UDA_LANDLOCK_EXECUTE_PATHS"}) {
        unsetenv(name);
    }
}

} // namespace

TEST_CASE("UDA_LANDLOCK accepts the shared boolean spellings in any case", "[landlock_config]")
{
    clear_environment();
    for (const char* on : {"1", "true", "TRUE", "Yes", "on", "ON"}) {
        setenv("UDA_LANDLOCK", on, 1);
        INFO(on);
        CHECK(policy_from_environment(false).enabled);
        CHECK(policy_from_environment(true).enabled);
    }
    for (const char* off : {"0", "false", "FaLsE", "no", "No", "off", "OFF"}) {
        setenv("UDA_LANDLOCK", off, 1);
        INFO(off);
        CHECK_FALSE(policy_from_environment(false).enabled);
        CHECK_FALSE(policy_from_environment(true).enabled);
    }
    clear_environment();
}

TEST_CASE("UDA_LANDLOCK rejects unrecognised values", "[landlock_config]")
{
    clear_environment();
    for (const char* bad : {"maybe", "ONN", "2", "of", " on", " "}) {
        setenv("UDA_LANDLOCK", bad, 1);
        INFO(bad);
        CHECK_THROWS_AS(policy_from_environment(true), std::runtime_error);
        CHECK_THROWS_AS(policy_from_environment(false), std::runtime_error);
    }
    clear_environment();
}

TEST_CASE("an empty UDA_LANDLOCK is unset", "[landlock_config]")
{
    clear_environment();
    setenv("UDA_LANDLOCK", "", 1);

    // The build default applies, in a Landlock build (true) and a build without Landlock (false)
    CHECK(policy_from_environment(true).enabled);
    CHECK_FALSE(policy_from_environment(false).enabled);

    // Paths set without a switch still request enforcement, as with no variable at all
    setenv("UDA_LANDLOCK_READONLY_PATHS", "/usr", 1);
    CHECK(policy_from_environment(false).enabled);
    CHECK(policy_from_environment(true).readonly_paths == std::vector<std::string>{"/usr"});

    // ... and a typo still refuses, with or without paths
    setenv("UDA_LANDLOCK", "ONN", 1);
    CHECK_THROWS_AS(policy_from_environment(false), std::runtime_error);
    clear_environment();
}

TEST_CASE("path lists without UDA_LANDLOCK request enforcement", "[landlock_config]")
{
    clear_environment();
    CHECK_FALSE(policy_from_environment(false).enabled);
    setenv("UDA_LANDLOCK_EXECUTE_PATHS", "/bin/true", 1);
    CHECK(policy_from_environment(false).enabled);
    clear_environment();
}

TEST_CASE("an empty path list is unset: it requests no policy", "[landlock_config]")
{
    for (const char* name : {"UDA_LANDLOCK_READONLY_PATHS", "UDA_LANDLOCK_READWRITE_PATHS", "UDA_LANDLOCK_EXECUTE_PATHS"}) {
        INFO(name);
        clear_environment();
        setenv(name, "", 1);
        // A build without Landlock (default off): nothing requested, so nothing to refuse
        CHECK_FALSE(policy_from_environment(false).enabled);
        // A Landlock build (default on): the default is unchanged, with no paths granted
        const auto policy = policy_from_environment(true);
        CHECK(policy.enabled);
        CHECK(policy.readonly_paths.empty());
        CHECK(policy.readwrite_paths.empty());
        CHECK(policy.execute_paths.empty());
        // ... and with the switch off, off
        setenv("UDA_LANDLOCK", "off", 1);
        CHECK_FALSE(policy_from_environment(true).enabled);
        unsetenv("UDA_LANDLOCK");
        // A non-empty one still requests a policy
        setenv(name, "/usr", 1);
        CHECK(policy_from_environment(false).enabled);
    }
    clear_environment();
}
