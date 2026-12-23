// catch includes
#include <catch2/catch_test_macros.hpp>

// std includes
#include <string>
#include <vector>

// uda includes
#include <client/accAPI.h>
#include <client/udaClient.h>
#include <clientserver/udaDefines.h>

namespace {

// Bit properties held in CLIENT_FLAGS::flags, and the bit each one controls
struct BitProperty {
    const char* name;
    unsigned int bit;
};

const std::vector<BitProperty> bit_properties = {
    {"altData", CLIENTFLAG_ALTDATA},
    {"reuseLastHandle", CLIENTFLAG_REUSELASTHANDLE},
    {"freeAndReuseLastHandle", CLIENTFLAG_FREEREUSELASTHANDLE},
    {"fileCache", CLIENTFLAG_FILECACHE},
    {"dbOnly", CLIENTFLAG_DB_ONLY},
    {"idleTimeout", CLIENTFLAG_IDLE_TIMEOUT},
};

const std::vector<std::string> get_properties = {
    "get_datadble", "get_dimdble", "get_timedble", "get_bytes", "get_bad",     "get_meta",
    "get_asis",     "get_uncal",   "get_notoff",   "get_synthetic", "get_scalar", "get_nodimdata",
};

void clear_all()
{
    for (const auto& property : bit_properties) {
        udaResetProperty(property.name);
    }
    for (const auto& property : get_properties) {
        udaResetProperty(property.c_str());
    }
    udaResetProperty("altRank");
}

} // namespace

TEST_CASE("Resetting a client property clears only that property's flag", "[client][properties]")
{
    for (const auto& reset : bit_properties) {
        SECTION(std::string("reset ") + reset.name) {
            clear_all();
            for (const auto& property : bit_properties) {
                udaSetProperty(property.name);
            }
            const unsigned int flags_before = udaClientFlags()->flags;
            for (const auto& property : bit_properties) {
                REQUIRE((flags_before & property.bit) != 0);
            }

            udaResetProperty(reset.name);

            for (const auto& property : bit_properties) {
                const bool expected_set = std::string(property.name) != reset.name;
                INFO(property.name << " after resetting " << reset.name);
                REQUIRE((udaClientFlags()->flags & property.bit) == (expected_set ? property.bit : 0u));
                REQUIRE((udaGetProperty(property.name) != 0) == expected_set);
            }
            // No other bits were touched either
            REQUIRE(udaClientFlags()->flags == (flags_before & ~reset.bit));
            clear_all();
        }
    }
}

TEST_CASE("Resetting a client property leaves unrelated settings alone", "[client][properties]")
{
    clear_all();
    udaSetProperty("altData");
    udaSetProperty("fileCache");
    udaSetProperty("get_bad");
    udaSetProperty("altRank=3");
    udaSetProperty("timeout=45");
    REQUIRE(udaGetProperty("altRank") == 3);

    // Resetting a bit property does not clear the other properties
    udaResetProperty("fileCache");
    REQUIRE(udaGetProperty("altData") != 0);
    REQUIRE(udaGetProperty("fileCache") == 0);
    REQUIRE(udaGetProperty("get_bad") == 1);
    REQUIRE(udaGetProperty("altRank") == 3);
    REQUIRE(udaGetProperty("timeout") == 45);

    // Resetting the value-taking and get_ properties does not clear the flags
    udaResetProperty("altRank");
    udaResetProperty("get_bad");
    REQUIRE(udaGetProperty("altRank") == 0);
    REQUIRE(udaGetProperty("get_bad") == 0);
    REQUIRE(udaGetProperty("altData") != 0);

    // Resetting a property that is not set, or an unknown one, changes nothing
    udaResetProperty("dbOnly");
    udaResetProperty("noSuchProperty");
    REQUIRE(udaGetProperty("altData") != 0);

    udaSetProperty("timeout=600");
    clear_all();
}

TEST_CASE("udaResetClientFlag clears only the bits it is given", "[client][flags]")
{
    const unsigned int bits[] = {CLIENTFLAG_ALTDATA, CLIENTFLAG_FILECACHE, CLIENTFLAG_REUSELASTHANDLE};
    for (const unsigned int bit : bits) {
        udaClientFlags()->flags = 0;
        for (const unsigned int b : bits) udaSetClientFlag(b);
        udaResetClientFlag(bit);
        REQUIRE(udaClientFlags()->flags == (CLIENTFLAG_ALTDATA | CLIENTFLAG_FILECACHE | CLIENTFLAG_REUSELASTHANDLE) - bit);
    }

    // The full reset value clears everything
    udaClientFlags()->flags = CLIENTFLAG_ALTDATA | CLIENTFLAG_FILECACHE;
    udaResetClientFlag((unsigned int)CLIENTFLAG_FULLRESET);
    REQUIRE(udaClientFlags()->flags == 0);
}

TEST_CASE("resetIdamPrivateFlag clears only the bits it is given", "[client][flags]")
{
    unsigned int* flags = udaPrivateFlags();
    const unsigned int all = PRIVATEFLAG_XDRFILE | PRIVATEFLAG_EXTERNAL | PRIVATEFLAG_CACHE;
    for (const unsigned int bit : {PRIVATEFLAG_XDRFILE, PRIVATEFLAG_EXTERNAL, PRIVATEFLAG_CACHE}) {
        *flags = all;
        resetIdamPrivateFlag(bit);
        REQUIRE(*flags == (all & ~bit));
    }

    *flags = all;
    resetIdamPrivateFlag(PRIVATEFLAG_FULLRESET);
    REQUIRE(*flags == 0);
}

TEST_CASE("noDimCompression survives udaSaveProperties and udaRestoreProperties", "[client_properties]")
{
    udaResetProperties();
    REQUIRE(udaGetProperty("noDimCompression") == 0);

    SECTION("saved off, set meanwhile, restored off") {
        const CLIENT_BLOCK saved = udaSaveProperties();
        udaSetProperty("noDimCompression");
        REQUIRE(udaGetProperty("noDimCompression") == 1);
        udaRestoreProperties(saved);
        CHECK(udaGetProperty("noDimCompression") == 0);
    }
    SECTION("saved on, reset meanwhile, restored on") {
        udaSetProperty("noDimCompression");
        const CLIENT_BLOCK saved = udaSaveProperties();
        udaResetProperties();
        REQUIRE(udaGetProperty("noDimCompression") == 0);
        udaRestoreProperties(saved);
        CHECK(udaGetProperty("noDimCompression") == 1);
    }
    udaResetProperties();
}
