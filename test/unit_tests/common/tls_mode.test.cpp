// Boolean and mode environment parsing in authentication/tls_mode.h: what empty, unrecognised and mixed-case
// values mean for each setting.

#include <catch2/catch_test_macros.hpp>

#include <authentication/tls_mode.h>

#include <cstdlib>
#include <string>

namespace {

// Sets (or unsets, for nullptr) an environment variable for one scope, and puts back what it held before.
class EnvVar
{
public:
    EnvVar(const char* name, const char* value) : name_(name)
    {
        if (const char* previous = std::getenv(name)) {
            had_previous_ = true;
            previous_     = previous;
        }
        if (value != nullptr) {
            setenv(name, value, 1);
        } else {
            unsetenv(name);
        }
    }
    ~EnvVar()
    {
        if (had_previous_) {
            setenv(name_.c_str(), previous_.c_str(), 1);
        } else {
            unsetenv(name_.c_str());
        }
    }
    EnvVar(const EnvVar&)            = delete;
    EnvVar& operator=(const EnvVar&) = delete;

private:
    std::string name_;
    std::string previous_;
    bool        had_previous_ = false;
};

constexpr const char* MODE   = "UDA_TEST_TLS_MODE";
constexpr const char* LEGACY = "UDA_TEST_TLS_LEGACY";

} // namespace

TEST_CASE("parseTlsMode is case-insensitive and anything unrecognised is off", "[tls_mode]")
{
    CHECK(parseTlsMode("off") == TlsMode::Off);
    CHECK(parseTlsMode("OFF") == TlsMode::Off);
    CHECK(parseTlsMode("server") == TlsMode::ServerOnly);
    CHECK(parseTlsMode("Server") == TlsMode::ServerOnly);
    CHECK(parseTlsMode("mutual") == TlsMode::Mutual);
    CHECK(parseTlsMode("MuTuAl") == TlsMode::Mutual);
    CHECK(parseTlsMode("") == TlsMode::Off);
    CHECK(parseTlsMode(nullptr) == TlsMode::Off);
    CHECK(parseTlsMode("bogus") == TlsMode::Off);
    CHECK(parseTlsMode("server-only") == TlsMode::Off);
}

TEST_CASE("isValidTlsModeEnv accepts only the three modes, in any case", "[tls_mode]")
{
    CHECK(isValidTlsModeEnv(MODE)); // unset
    for (const char* ok : {"off", "SERVER", "Mutual"}) {
        EnvVar v(MODE, ok);
        INFO(ok);
        CHECK(isValidTlsModeEnv(MODE));
    }
    for (const char* bad : {"", "bogus", "on", "1", "server-only"}) {
        EnvVar v(MODE, bad);
        INFO(bad);
        CHECK_FALSE(isValidTlsModeEnv(MODE));
    }
}

TEST_CASE("getTlsMode: the mode variable wins, the legacy flag only enables mutual", "[tls_mode]")
{
    SECTION("neither set") {
        EnvVar m(MODE, nullptr), l(LEGACY, nullptr);
        CHECK(getTlsMode(MODE, LEGACY) == TlsMode::Off);
    }
    SECTION("the mode variable decides, whatever it holds, and the legacy flag is ignored") {
        EnvVar l(LEGACY, "1");
        for (const char* v : {"off", "", "bogus"}) {
            EnvVar m(MODE, v);
            INFO(v);
            CHECK(getTlsMode(MODE, LEGACY) == TlsMode::Off);
        }
        EnvVar m(MODE, "Server");
        CHECK(getTlsMode(MODE, LEGACY) == TlsMode::ServerOnly);
    }
    SECTION("a true legacy flag means mutual") {
        EnvVar m(MODE, nullptr);
        for (const char* v : {"1", "true", "TRUE", "Yes", "on", "ON"}) {
            EnvVar l(LEGACY, v);
            INFO(v);
            CHECK(getTlsMode(MODE, LEGACY) == TlsMode::Mutual);
        }
    }
    SECTION("a false, empty or unrecognised legacy flag means off") {
        EnvVar m(MODE, nullptr);
        for (const char* v : {"0", "false", "No", "OFF", "", "maybe", "2", " 1"}) {
            EnvVar l(LEGACY, v);
            INFO(v);
            CHECK(getTlsMode(MODE, LEGACY) == TlsMode::Off);
        }
    }
}

TEST_CASE("isValidLegacyTlsFlagEnv: unset, empty and the eight booleans are valid, any other text is not", "[tls_mode]")
{
    {
        EnvVar l(LEGACY, nullptr);
        CHECK(isValidLegacyTlsFlagEnv(LEGACY));
    }
    for (const char* v : {"", "1", "0", "true", "false", "TRUE", "False", "yes", "no", "Yes", "NO", "on", "off", "ON", "Off"}) {
        EnvVar l(LEGACY, v);
        INFO("[" << v << "]");
        CHECK(isValidLegacyTlsFlagEnv(LEGACY));
    }
    for (const char* v : {"y", "n", "t", "enable", "enabled", "disable", "ture", "01", "00", "2", "-1", " 1", "1 ", "on ", "yes please",
                          "mutual", "server", "tls", "maybe"}) {
        EnvVar l(LEGACY, v);
        INFO("[" << v << "]");
        CHECK_FALSE(isValidLegacyTlsFlagEnv(LEGACY));
    }
}

TEST_CASE("serverTlsConfigError refuses an unrecognised legacy flag, but only when the mode variable is not set", "[tls_mode]")
{
    SECTION("nothing set") {
        EnvVar m("UDA_SERVER_TLS_MODE", nullptr), l("UDA_SERVER_SSL_AUTHENTICATE", nullptr);
        CHECK(serverTlsConfigError().empty());
    }
    SECTION("a recognised legacy flag") {
        EnvVar m("UDA_SERVER_TLS_MODE", nullptr);
        for (const char* v : {"1", "true", "on", "yes", "0", "false", "off", "no", ""}) {
            EnvVar l("UDA_SERVER_SSL_AUTHENTICATE", v);
            INFO("[" << v << "]");
            CHECK(serverTlsConfigError().empty());
        }
    }
    SECTION("an unrecognised legacy flag is named, with its value") {
        EnvVar m("UDA_SERVER_TLS_MODE", nullptr);
        EnvVar l("UDA_SERVER_SSL_AUTHENTICATE", "enable");
        const std::string message = serverTlsConfigError();
        CHECK(message.find("UDA_SERVER_SSL_AUTHENTICATE") != std::string::npos);
        CHECK(message.find("'enable'") != std::string::npos);
    }
    SECTION("the legacy flag is ignored when the mode variable is set") {
        EnvVar l("UDA_SERVER_SSL_AUTHENTICATE", "enable");
        {
            EnvVar m("UDA_SERVER_TLS_MODE", "off");
            CHECK(serverTlsConfigError().empty());
        }
        {
            EnvVar m("UDA_SERVER_TLS_MODE", "sever");
            CHECK(serverTlsConfigError().find("UDA_SERVER_TLS_MODE") != std::string::npos);
        }
    }
}

TEST_CASE("clientTlsVerifyHostname stays on unless the value is a recognised false", "[tls_mode]")
{
    {
        EnvVar v("UDA_CLIENT_TLS_VERIFY_HOSTNAME", nullptr);
        CHECK(clientTlsVerifyHostname());
    }
    for (const char* off : {"0", "false", "FALSE", "No", "oFf"}) {
        EnvVar v("UDA_CLIENT_TLS_VERIFY_HOSTNAME", off);
        INFO(off);
        CHECK_FALSE(clientTlsVerifyHostname());
    }
    for (const char* on : {"1", "true", "yes", "on", "", "maybe", "2", "disable"}) {
        EnvVar v("UDA_CLIENT_TLS_VERIFY_HOSTNAME", on);
        INFO(on);
        CHECK(clientTlsVerifyHostname());
    }
}
