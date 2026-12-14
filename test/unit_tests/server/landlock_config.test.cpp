// UDA_LANDLOCK parsing in policy_from_environment: the accepted spellings, and that anything else, the empty
// string included, is an error rather than a fallback to the default (a typo must not leave a server unconfined).
// Runs on any platform: landlock_config.cpp does not call into the kernel.

#include <catch2/catch_test_macros.hpp>

#include <server/landlock.h>

#include <cstdlib>
#include <stdexcept>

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

TEST_CASE("UDA_LANDLOCK rejects empty and unrecognised values", "[landlock_config]")
{
    clear_environment();
    for (const char* bad : {"", "maybe", "ONN", "2", "of", " on"}) {
        setenv("UDA_LANDLOCK", bad, 1);
        INFO(bad);
        CHECK_THROWS_AS(policy_from_environment(true), std::runtime_error);
        CHECK_THROWS_AS(policy_from_environment(false), std::runtime_error);
    }
    clear_environment();
}
