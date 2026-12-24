// A dimension of a composite signal replaced with a dimension of another signal: what it says about its errors must
// describe the error arrays it has, and each array must have one owner (run under AddressSanitizer to check that).
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <vector>

#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>

// serverGetData.cpp; internal to the server, so not in its installed header
int swap_signal_dim(DIMCOMPOSITE dimcomposite, DATA_BLOCK* data_block, DATA_BLOCK* data_block2);
int swap_signal_error(DATA_BLOCK* data_block, DATA_BLOCK* data_block2, int asymmetry);
int swap_signal_dim_error(DIMCOMPOSITE dimcomposite, DATA_BLOCK* data_block, DATA_BLOCK* data_block2, int asymmetry);

namespace {

template <typename T>
char* copy(const std::vector<T>& values)
{
    auto* bytes = static_cast<char*>(malloc(values.size() * sizeof(T)));
    memcpy(bytes, values.data(), values.size() * sizeof(T));
    return bytes;
}

// A block with dimensions of three doubles, freed as the server frees it
struct Block {
    DATA_BLOCK block;

    explicit Block(int rank)
    {
        initDataBlock(&block);
        block.rank = rank;
        block.dims = static_cast<DIMS*>(malloc(rank * sizeof(DIMS)));
        for (int i = 0; i < rank; ++i) {
            initDimBlock(&block.dims[i]);
            block.dims[i].data_type = UDA_TYPE_DOUBLE;
            block.dims[i].dim_n = 3;
            block.dims[i].dim = copy<double>({1, 2, 3});
        }
    }
    ~Block() { freeDataBlock(&block); }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;

    DIMS& dim(int i) { return block.dims[i]; }
};

int replace_first(Block& target, Block& source)
{
    DIMCOMPOSITE composite;
    memset(&composite, 0, sizeof(composite));
    composite.from_dim = 0;
    composite.to_dim = 0;
    return swap_signal_dim(composite, &target.block, &source.block);
}

// The replaced dimension has asymmetric short errors and a model with four parameters: none of it may remain
void give_old_errors(DIMS& dim)
{
    dim.error_type = UDA_TYPE_SHORT;
    dim.errasymmetry = 1;
    dim.errhi = copy<short>({1, 1, 1});
    dim.errlo = copy<short>({2, 2, 2});
    dim.error_model = ERROR_MODEL_DEFAULT_ASYMMETRIC;
    dim.error_param_n = 4;
}

} // namespace

TEST_CASE("a replaced composite dimension has the symmetric errors of its source", "[server][composite]")
{
    Block target(2);
    Block source(1);
    SECTION("the replaced dimension had no errors") {}
    SECTION("the replaced dimension had other errors") { give_old_errors(target.dim(0)); }

    source.dim(0).error_type = UDA_TYPE_DOUBLE;
    source.dim(0).errhi = copy<double>({0.5, 0.25, 0.125});

    REQUIRE(replace_first(target, source) == 0);
    const DIMS& dim = target.dim(0);
    CHECK(dim.error_type == UDA_TYPE_DOUBLE);
    CHECK(dim.errasymmetry == 0);
    CHECK(dim.error_model == ERROR_MODEL_UNKNOWN);
    CHECK(dim.error_param_n == 0);
    CHECK(dim.errlo == nullptr);
    REQUIRE(dim.errhi != nullptr);
    CHECK(reinterpret_cast<const double*>(dim.errhi)[2] == 0.125);
}

TEST_CASE("a replaced composite dimension has no errors when those of its source are asymmetric", "[server][composite]")
{
    Block target(2);
    Block source(1);
    SECTION("the replaced dimension had no errors") {}
    SECTION("the replaced dimension had other errors") { give_old_errors(target.dim(0)); }

    source.dim(0).error_type = UDA_TYPE_DOUBLE;
    source.dim(0).errasymmetry = 1;
    source.dim(0).errhi = copy<double>({0.5, 0.25, 0.125});
    source.dim(0).errlo = copy<double>({4, 5, 6});

    REQUIRE(replace_first(target, source) == 0);
    const DIMS& dim = target.dim(0);
    CHECK(dim.error_type == UDA_TYPE_UNKNOWN);
    CHECK(dim.errasymmetry == 0);
    CHECK(dim.error_model == ERROR_MODEL_UNKNOWN);
    CHECK(dim.error_param_n == 0);
    CHECK(dim.errhi == nullptr);
    CHECK(dim.errlo == nullptr);
}

TEST_CASE("a composite dimension that one of the signals does not have is refused", "[server][composite]")
{
    // to_dim, from_dim; from_dim -1 takes the data of the other signal
    const int cases[][2] = {{2, 0}, {0, 1}, {2, -1}};
    for (const auto& c : cases) {
        CAPTURE(c[0], c[1]);
        // each block has one more entry than its rank says, so that using it is seen here and is not an invalid access
        Block target(3);
        Block source(2);
        target.block.rank = 2;
        source.block.rank = 1;
        source.block.data = copy<double>({7, 8, 9});
        source.block.data_n = 3;
        source.block.data_type = UDA_TYPE_DOUBLE;
        DIMCOMPOSITE composite;
        memset(&composite, 0, sizeof(composite));
        composite.to_dim = c[0];
        composite.from_dim = c[1];
        const char* const dims[] = {target.dim(0).dim, target.dim(1).dim, target.dim(2).dim, source.dim(0).dim, source.dim(1).dim};
        CHECK(swap_signal_dim(composite, &target.block, &source.block) != 0);
        CHECK(target.dim(0).dim == dims[0]);
        CHECK(target.dim(1).dim == dims[1]);
        CHECK(target.dim(2).dim == dims[2]);
        CHECK(source.dim(0).dim == dims[3]);
        CHECK(source.dim(1).dim == dims[4]);
        target.block.rank = 3;      // for the release of every entry
        source.block.rank = 2;
    }
}

TEST_CASE("the last dimension of each signal, and the data of the other, can still be used", "[server][composite]")
{
    Block target(2);
    Block source(1);
    source.block.data = copy<double>({7, 8, 9});
    source.block.data_n = 3;
    source.block.data_type = UDA_TYPE_DOUBLE;
    DIMCOMPOSITE composite;
    memset(&composite, 0, sizeof(composite));
    composite.to_dim = 1;
    composite.from_dim = -1;
    REQUIRE(swap_signal_dim(composite, &target.block, &source.block) == 0);
    CHECK(reinterpret_cast<const double*>(target.dim(1).dim)[2] == 9);
    composite.to_dim = 0;
    composite.from_dim = 0;
    REQUIRE(swap_signal_dim(composite, &target.block, &source.block) == 0);
    CHECK(reinterpret_cast<const double*>(target.dim(0).dim)[2] == 3);
    // a negative to_dim replaces nothing, as before
    composite.to_dim = -1;
    CHECK(swap_signal_dim(composite, &target.block, &source.block) == 0);
}

namespace {

// Give a block with one dimension three doubles as data, or none
void give_data(Block& block, bool empty)
{
    block.block.data_type = UDA_TYPE_DOUBLE;
    block.block.data_n = empty ? 0 : 3;
    block.block.data = empty ? nullptr : copy<double>({4, 5, 6});
    if (empty) {
        block.dim(0).dim_n = 0;
        free(block.dim(0).dim);
        block.dim(0).dim = nullptr;
    }
}

// Replace the errors of the signal, or of its dimension
int replace_errors(Block& target, Block& source, bool of_dimension, int asymmetry)
{
    if (!of_dimension) {
        return swap_signal_error(&target.block, &source.block, asymmetry);
    }
    DIMCOMPOSITE composite;
    memset(&composite, 0, sizeof(composite));
    composite.from_dim = -1;
    composite.to_dim = 0;
    return swap_signal_dim_error(composite, &target.block, &source.block, asymmetry);
}

} // namespace

TEST_CASE("replaced upper errors do not keep the old lower errors", "[server][composite]")
{
    for (bool of_dimension : {false, true}) {
        CAPTURE(of_dimension);
        Block target(1);
        Block source(1);
        give_data(target, false);
        give_data(source, false);
        DATA_BLOCK& data = target.block;
        data.error_type = UDA_TYPE_SHORT;
        data.errasymmetry = 1;
        data.errhi = copy<short>({1, 1, 1});
        data.errlo = copy<short>({2, 2, 2});
        give_old_errors(target.dim(0));

        REQUIRE(replace_errors(target, source, of_dimension, 0) == 0);
        const char* upper = of_dimension ? target.dim(0).errhi : data.errhi;
        CHECK(reinterpret_cast<const double*>(upper)[2] == 6);
        CHECK((of_dimension ? target.dim(0).errlo : data.errlo) == nullptr);
        CHECK((of_dimension ? target.dim(0).errasymmetry : data.errasymmetry) == 0);
        CHECK((of_dimension ? target.dim(0).error_type : data.error_type) == UDA_TYPE_DOUBLE);
    }
}

TEST_CASE("both errors of a signal with no points can be replaced", "[server][composite]")
{
    for (bool of_dimension : {false, true}) {
        CAPTURE(of_dimension);
        Block target(1);
        Block upper(1);
        Block lower(1);
        give_data(target, true);
        give_data(upper, true);
        give_data(lower, true);
        CHECK(replace_errors(target, upper, of_dimension, 0) == 0);
        CHECK(replace_errors(target, lower, of_dimension, 1) == 0);
    }
}
