// Batch requests through the fat client, which reads the data in this process (fatServer.cpp) with the test plugin.
// CTest sets UDA_PLUGIN_CONFIG and UDA_PLUGIN_DIR (see CMakeLists.txt).
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>

namespace {

const char* const good = "TESTPLUGIN::array1dtest()";
const char* const silent = "TESTPLUGIN::silent_error_test()";    // fails, and records no error
const char* const null_dims = "TESTPLUGIN::nulldimstest()";      // fails with a rank and no dimensions

int batch(std::vector<const char*> signals, std::vector<int>& handles)
{
    std::vector<const char*> sources(signals.size(), "");
    handles.assign(signals.size(), -1);
    return idamGetBatchAPI(signals.data(), sources.data(), static_cast<int>(signals.size()), handles.data());
}

} // namespace

TEST_CASE("a fat client batch succeeds when every item does", "[fatclient][batch]")
{
    std::vector<int> handles;
    REQUIRE(batch({good, good}, handles) == 0);
    for (int handle : handles) {
        CHECK(getIdamErrorCode(handle) == 0);
        CHECK(getIdamDataNum(handle) == 100);
        udaFree(handle);
    }
}

TEST_CASE("a fat client batch fails when any item fails without an error record", "[fatclient][batch]")
{
    std::vector<int> handles;
    const std::vector<std::vector<const char*>> batches = {{good, silent, good}, {silent, good}, {good, silent}};
    for (const auto& signals : batches) {
        const int rc = batch(signals, handles);
        CHECK(rc == -9876);
        CHECK(getIdamErrorCode(rc) == 9876);
    }
}

TEST_CASE("a fat client batch survives an item that fails before its dimensions are allocated", "[fatclient][batch]")
{
    std::vector<int> handles;
    const std::vector<std::vector<const char*>> batches = {{good, null_dims, good}, {null_dims, good}, {good, null_dims}};
    for (const auto& signals : batches) {
        const int rc = batch(signals, handles);
        CHECK(rc < 0);
        CHECK(std::string(getIdamErrorMsg(rc)).find("simulated read failure") != std::string::npos);
    }
}

TEST_CASE("a fat client request fails when its plugin records an error with code 0", "[fatclient][batch]")
{
    const char* const zero_code = "TESTPLUGIN::zero_code_error_test()";
    std::vector<int> handles;
    for (const int rc : {idamGetAPI(zero_code, ""), batch({good, zero_code}, handles), batch({zero_code, good}, handles)}) {
        CHECK(rc == -999);
    }
    CHECK(getIdamErrorCode(-999) == 999);
    CHECK(std::string(getIdamErrorMsg(-999)).find("Error recorded with code 0") != std::string::npos);
}
