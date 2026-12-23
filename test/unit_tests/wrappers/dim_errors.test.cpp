// The uncertainties of a dimension through the C++ wrapper. The data block is filled in by hand, as a reply that carries an
// error model and no error arrays leaves it: no server is needed.
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <typeinfo>
#include <vector>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaTypes.h>

#include <c++/dim.hpp>
#define private public    // a Result is otherwise made only by a Client, from a reply
#include <c++/result.hpp>
#undef private

namespace {

int block_with_dimension()
{
    const int handle = udaGetNewDataHandle();
    REQUIRE(handle >= 0);
    DATA_BLOCK* block = getIdamDataBlock(handle);
    initDataBlock(block);
    block->data_type = UDA_TYPE_FLOAT;
    block->data_n = 3;
    block->data = static_cast<char*>(calloc(3, sizeof(float)));
    block->rank = 1;
    block->dims = static_cast<DIMS*>(malloc(sizeof(DIMS)));
    initDimBlock(block->dims);
    const double values[3] = {4, 8, 12};
    block->dims[0].data_type = UDA_TYPE_DOUBLE;
    block->dims[0].dim_n = 3;
    block->dims[0].dim = static_cast<char*>(malloc(sizeof(values)));
    memcpy(block->dims[0].dim, values, sizeof(values));
    block->dims[0].errhi = static_cast<char*>(calloc(3, sizeof(double)));
    return handle;
}

} // namespace

TEST_CASE("the first request for the errors of a dimension with an error model returns them", "[cpp][errors]")
{
    const int handle = block_with_dimension();
    const float params[2] = {2.0f, 0.25f};
    putIdamDimErrorModel(handle, 0, ERROR_MODEL_DEFAULT, 2, params);

    const uda::Result result(handle);
    const uda::Dim errors = result.dim(0, uda::Result::ERRORS);
    REQUIRE_FALSE(errors.isNull());
    CHECK(errors.type() == typeid(double));
    CHECK(errors.as<double>() == std::vector<double>{3, 4, 5});
}

TEST_CASE("a dimension without errors or a model still has null errors", "[cpp][errors]")
{
    const uda::Result result(block_with_dimension());
    CHECK(result.dim(0, uda::Result::ERRORS).isNull());
    CHECK(result.dim(0, uda::Result::ERRORS).isNull());
}
