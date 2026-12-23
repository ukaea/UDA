// catch includes
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// std includes
#include <cstdlib>
#include <string>
#include <vector>

// uda includes
#include <common/uda_env_options.hpp>

namespace {
class EnvFixture
{
    public:
    EnvFixture(std::string_view name, std::string_view val)
    :name(name), value(val)
    {
       setenv(this->name.c_str(), value.c_str(), 1);
    }

    ~EnvFixture()
    {
        unsetenv(name.c_str());
    }

    std::string name;
    std::string value;
};
} // anon namespace

namespace uda_env = uda::common::env_config;

SCENARIO( "uda options stored in env vars can be interpreted", "[uda-env]" )
{
    GIVEN( "an existing environment variable" )
    {
        AND_GIVEN( "The variable is truthy" )
        {
            auto value = GENERATE("1", "true", "yes", "on", "ON", "TRUE", "YeS");
            std::string name = std::string("UDA_ENV_TEST_VAR_EXISTS_") + value;
            EnvFixture env(name, value);

            THEN( "check evaluates to true" )
            {
                REQUIRE( uda_env::evaluate_bool_param(name.c_str()) );
            }
        }
        AND_GIVEN( "The variable is falsey" )
        {
            auto value = GENERATE("0", "false", "no", "off", "OFF","FALSE", "FaLSe");
            std::string name = std::string("UDA_ENV_TEST_VAR_EXISTS_") + value;
            EnvFixture env(name, value);

            THEN( "string match fails for list of truthy values" )
            {
                REQUIRE( !  uda_env::match_custom_values(name.c_str(), uda_env::truthy_values) );
            }
            THEN( "string match passes for list of falsey values" )
            {
                REQUIRE(  uda_env::match_custom_values(name.c_str(), uda_env::falsey_values) );
            }
            AND_THEN( "check evaluates to false" )
            {
                REQUIRE( ! uda_env::evaluate_bool_param(name.c_str()) );
            }
        }
        AND_GIVEN( "The variable has an unexpected value" )
        {
            auto value = GENERATE("fake", "not_in_list", "TYPO");
            std::string name = std::string("UDA_ENV_TEST_VAR_EXISTS_") + value;
            EnvFixture env(name, value);

            THEN( "string match fails for lists of both truthy and falsey values" )
            {
                REQUIRE( ! uda_env::strings_match(name, uda_env::falsey_values) );
                REQUIRE( ! uda_env::strings_match(name, uda_env::truthy_values) );
                AND_THEN( "check evaluates false" )
                {
                    REQUIRE( ! uda_env::evaluate_bool_param(name.c_str()) );
                }
            }
        }
        AND_GIVEN( "A custom list of accepted values" )
        {
            std::vector<std::string> accepted_values {"ENUM1", "ENUM2", "ENUM3"};

            WHEN( "the value is in the accepted list")
            {
                auto value = GENERATE("ENUM1", "ENUM2", "ENUM3");
                std::string name = std::string("UDA_ENV_TEST_VAR2_EXISTS_") + value;
                EnvFixture env(name, value);
                THEN( "string match passes for list of accepted values" )
                {
                    REQUIRE( uda_env::match_custom_values(name.c_str(), accepted_values) );
                }
            }
            WHEN( "the value is not in the accepted list")
            {
                auto value = GENERATE("fake", "not_in_list", "TYPO");
                std::string name = std::string("UDA_ENV_TEST_VAR2_EXISTS_") + value;
                EnvFixture env(name, value);
                THEN( "string match fails for list of accepted values" )
                {
                    REQUIRE( ! uda_env::match_custom_values(name.c_str(), accepted_values) );
                }
            }
        }
    }

    GIVEN( "a non-existent environment variable" )
    {
        const char* name = "UDA_ENV_TEST_VAR_UNSET";
        unsetenv(name);
        WHEN( "A default value of true is used" )
        {
            bool default_value = true;
            THEN( "check evaluates true" )
            {
                REQUIRE( uda_env::evaluate_bool_param(name, default_value) );
            }
        }
        WHEN( "A default value of false is used" )
        {
            bool default_value = false;
            THEN( "check evaluates false" )
            {
                REQUIRE( ! uda_env::evaluate_bool_param(name, default_value) );
            }
        }

    }
}

SCENARIO( "parse_bool separates true, false and not-a-boolean", "[uda-env]" )
{
    for (const char* text : {"1", "true", "yes", "on", "ON", "TRUE", "YeS"}) {
        INFO( text );
        REQUIRE( uda_env::parse_bool(text) == std::optional<bool>(true) );
    }
    for (const char* text : {"0", "false", "no", "off", "OFF", "FALSE", "FaLSe"}) {
        INFO( text );
        REQUIRE( uda_env::parse_bool(text) == std::optional<bool>(false) );
    }
    for (const char* text : {"", " ", "2", "fake", "TYPO", " on", "on ", "of"}) {
        INFO( text );
        REQUIRE( ! uda_env::parse_bool(text).has_value() );
    }
}

SCENARIO( "env_bool gives each state of a setting one defined meaning", "[uda-env]" )
{
    const std::string name = "UDA_ENV_TEST_ENV_BOOL";
    unsetenv(name.c_str());
    std::vector<std::string> warnings;
    const uda_env::WarnFn warn = [&] (const std::string& message) { warnings.push_back(message); };

    GIVEN( "the variable is unset" )
    {
        THEN( "the unset value applies, without a warning" )
        {
            REQUIRE( uda_env::env_bool(name, true, false, warn) );
            REQUIRE( ! uda_env::env_bool(name, false, true, warn) );
            REQUIRE( warnings.empty() );
        }
    }
    GIVEN( "the variable is empty" )
    {
        EnvFixture env(name, "");
        THEN( "it counts as unset" )
        {
            REQUIRE( uda_env::env_bool(name, true, false, warn) );
            REQUIRE( warnings.empty() );
        }
    }
    GIVEN( "the variable is a recognised boolean" )
    {
        EnvFixture env(name, "Off");
        THEN( "its value applies whatever the defaults are" )
        {
            REQUIRE( ! uda_env::env_bool(name, true, true, warn) );
            REQUIRE( warnings.empty() );
        }
    }
    GIVEN( "the variable is not a boolean" )
    {
        EnvFixture env(name, "banana");
        THEN( "the invalid value applies and one warning names the variable, the text and the value applied" )
        {
            REQUIRE( ! uda_env::env_bool(name, true, false, warn) );
            REQUIRE( warnings.size() == 1 );
            REQUIRE( warnings[0].find(name) != std::string::npos );
            REQUIRE( warnings[0].find("banana") != std::string::npos );
            REQUIRE( warnings[0].find("using off") != std::string::npos );

            REQUIRE( uda_env::env_bool(name, false, true, warn) );
            REQUIRE( warnings.size() == 2 );
            REQUIRE( warnings[1].find("using on") != std::string::npos );
        }
        THEN( "no sink is needed" )
        {
            REQUIRE( ! uda_env::env_bool(name, true, false) );
        }
    }
}

SCENARIO( "UDA_PLUGIN_FAIL_ON_LOAD is off unless asked for, and strict on invalid values", "[uda-env]" )
{
    const char* name = "UDA_PLUGIN_FAIL_ON_LOAD";
    unsetenv(name);
    std::vector<std::string> warnings;
    const uda_env::WarnFn warn = [&] (const std::string& message) { warnings.push_back(message); };

    uda_env::reset_plugin_fail_on_load();
    REQUIRE( ! uda_env::plugin_fail_on_load(warn) );        // unset
    {
        EnvFixture env(name, "");
        uda_env::reset_plugin_fail_on_load();
        REQUIRE( ! uda_env::plugin_fail_on_load(warn) );    // empty
    }
    for (const char* value : {"1", "true", "YES", "on"}) {
        EnvFixture env(name, value);
        uda_env::reset_plugin_fail_on_load();
        REQUIRE( uda_env::plugin_fail_on_load(warn) );
    }
    for (const char* value : {"0", "false", "No", "OFF"}) {  // was on: any value used to turn it on
        EnvFixture env(name, value);
        uda_env::reset_plugin_fail_on_load();
        REQUIRE( ! uda_env::plugin_fail_on_load(warn) );
    }
    REQUIRE( warnings.empty() );
    {
        EnvFixture env(name, "maybe");
        uda_env::reset_plugin_fail_on_load();
        REQUIRE( uda_env::plugin_fail_on_load(warn) );
        REQUIRE( warnings.size() == 1 );
        // read once per process: later calls (one per plugin library) neither read again nor warn again
        for (int i = 0; i < 5; ++i) {
            REQUIRE( uda_env::plugin_fail_on_load(warn) );
        }
        REQUIRE( warnings.size() == 1 );
        unsetenv(name);
        REQUIRE( uda_env::plugin_fail_on_load(warn) );   // still the value read first
        REQUIRE( warnings[0].find("maybe") != std::string::npos );
        REQUIRE( warnings[0].find("using on") != std::string::npos );
    }
}

SCENARIO( "evaluate_bool_param is env_bool with the default for unset and invalid", "[uda-env]" )
{
    const std::string name = "UDA_ENV_TEST_EVALUATE";
    for (bool default_value : {true, false}) {
        unsetenv(name.c_str());
        REQUIRE( uda_env::evaluate_bool_param(name, default_value) == default_value );
        { EnvFixture env(name, ""); REQUIRE( uda_env::evaluate_bool_param(name, default_value) == default_value ); }
        { EnvFixture env(name, "banana"); REQUIRE( uda_env::evaluate_bool_param(name, default_value) == default_value ); }
        { EnvFixture env(name, "on"); REQUIRE( uda_env::evaluate_bool_param(name, default_value) ); }
        { EnvFixture env(name, "off"); REQUIRE( ! uda_env::evaluate_bool_param(name, default_value) ); }
    }
}

SCENARIO( "UDA_SERVER_SESSION_ABORT: on when unset, a boolean when valid, off with a warning when not", "[uda-env]" )
{
    const char* name = "UDA_SERVER_SESSION_ABORT";
    unsetenv(name);
    std::vector<std::string> warnings;
    const uda_env::WarnFn warn = [&] (const std::string& message) { warnings.push_back(message); };

    REQUIRE( uda_env::session_abort_enabled(warn) );
    { EnvFixture env(name, ""); REQUIRE( uda_env::session_abort_enabled(warn) ); }
    { EnvFixture env(name, "1"); REQUIRE( uda_env::session_abort_enabled(warn) ); }
    { EnvFixture env(name, "0"); REQUIRE( ! uda_env::session_abort_enabled(warn) ); }
    REQUIRE( warnings.empty() );
    {
        EnvFixture env(name, "banana");
        REQUIRE( ! uda_env::session_abort_enabled(warn) );
        REQUIRE( warnings.size() == 1 );
        REQUIRE( warnings[0].find(name) != std::string::npos );
        REQUIRE( warnings[0].find("banana") != std::string::npos );
        REQUIRE( warnings[0].find("using off") != std::string::npos );
    }
}

SCENARIO( "UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS: 30 when unset, 1 to 3600 when valid, 30 with a warning when not", "[uda-env]" )
{
    const char* name = "UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS";
    unsetenv(name);
    std::vector<std::string> warnings;
    const uda_env::WarnFn warn = [&] (const std::string& message) { warnings.push_back(message); };

    REQUIRE( uda_env::handshake_timeout_seconds(warn) == 30 );
    { EnvFixture env(name, ""); REQUIRE( uda_env::handshake_timeout_seconds(warn) == 30 ); }
    { EnvFixture env(name, "1"); REQUIRE( uda_env::handshake_timeout_seconds(warn) == 1 ); }
    { EnvFixture env(name, "3600"); REQUIRE( uda_env::handshake_timeout_seconds(warn) == 3600 ); }
    REQUIRE( warnings.empty() );
    for (const std::string value : {"0", "-1", "3601", "99999999999999999999", "10s", "1.5", " 10", "+10", "banana"}) {
        CAPTURE( value );
        warnings.clear();
        EnvFixture env(name, value);
        REQUIRE( uda_env::handshake_timeout_seconds(warn) == 30 );
        REQUIRE( warnings.size() == 1 );
        REQUIRE( warnings[0] == std::string(name) + "=" + value + " is not a whole number from 1 to 3600: using 30" );
        REQUIRE( uda_env::handshake_timeout_seconds() == 30 );
    }
}

SCENARIO( "UDA_PLUGIN_FAIL_ON_LOAD warns at the first call with a sink, even if a call without one read it first", "[uda-env]" )
{
    const char* name = "UDA_PLUGIN_FAIL_ON_LOAD";
    EnvFixture env(name, "perhaps");
    uda_env::reset_plugin_fail_on_load();
    std::vector<std::string> warnings;
    const uda_env::WarnFn warn = [&] (const std::string& message) { warnings.push_back(message); };

    REQUIRE( uda_env::plugin_fail_on_load() );          // e.g. the lazy-load check, which has no sink
    REQUIRE( warnings.empty() );
    REQUIRE( uda_env::plugin_fail_on_load(warn) );      // a later caller with a sink gets the warning
    REQUIRE( warnings.size() == 1 );
    REQUIRE( warnings[0].find("perhaps") != std::string::npos );
    REQUIRE( uda_env::plugin_fail_on_load(warn) );
    REQUIRE( warnings.size() == 1 );
    uda_env::reset_plugin_fail_on_load();
}
