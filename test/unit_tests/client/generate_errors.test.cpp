// Uncertainties the client generates from an error model (generateErrors.cpp). The data block is filled in by hand, as
// a reply that carries a model and no error arrays leaves it: no server is needed.
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <type_traits>
#include <vector>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <clientserver/allocData.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaTypes.h>

namespace {

template <typename T> constexpr int type_code = UDA_TYPE_UNKNOWN;
template <> constexpr int type_code<char> = UDA_TYPE_CHAR;
template <> constexpr int type_code<signed char> = UDA_TYPE_CHAR;
template <> constexpr int type_code<short> = UDA_TYPE_SHORT;
template <> constexpr int type_code<int> = UDA_TYPE_INT;
template <> constexpr int type_code<long> = UDA_TYPE_LONG;
template <> constexpr int type_code<long long> = UDA_TYPE_LONG64;
template <> constexpr int type_code<unsigned char> = UDA_TYPE_UNSIGNED_CHAR;
template <> constexpr int type_code<unsigned short> = UDA_TYPE_UNSIGNED_SHORT;
template <> constexpr int type_code<unsigned int> = UDA_TYPE_UNSIGNED_INT;
template <> constexpr int type_code<unsigned long> = UDA_TYPE_UNSIGNED_LONG;
template <> constexpr int type_code<unsigned long long> = UDA_TYPE_UNSIGNED_LONG64;
template <> constexpr int type_code<float> = UDA_TYPE_FLOAT;
template <> constexpr int type_code<double> = UDA_TYPE_DOUBLE;

template <typename T> char* heap_copy(const std::vector<T>& values)
{
    auto* data = static_cast<char*>(malloc(values.size() * sizeof(T)));
    memcpy(data, values.data(), values.size() * sizeof(T));
    return data;
}

// Error arrays are allocated, but not filled, when a reply has none: give them recognisable contents
char* unset_errors(size_t bytes)
{
    auto* data = static_cast<char*>(malloc(bytes));
    memset(data, 0x5a, bytes);
    return data;
}

class Block
{
public:
    Block() : handle(udaGetNewDataHandle())
    {
        REQUIRE(handle >= 0);
        initDataBlock(getIdamDataBlock(handle));
    }
    ~Block()
    {
        udaResetProperty("get_synthetic");
        udaFree(handle);
    }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;

    template <typename T> void signal(const std::vector<T>& values)
    {
        DATA_BLOCK* block = getIdamDataBlock(handle);
        block->data_type = type_code<T>;
        block->data_n = static_cast<int>(values.size());
        block->data = heap_copy(values);
        block->errhi = unset_errors(values.size() * sizeof(T));
    }

    template <typename T> void dimension(const std::vector<T>& values)
    {
        DATA_BLOCK* block = getIdamDataBlock(handle);
        block->rank = 1;
        block->dims = static_cast<DIMS*>(malloc(sizeof(DIMS)));
        initDimBlock(block->dims);
        block->dims[0].data_type = type_code<T>;
        block->dims[0].dim_n = static_cast<int>(values.size());
        block->dims[0].dim = heap_copy(values);
        block->dims[0].errhi = unset_errors(values.size() * sizeof(T));
    }

    void signal_model(int model, std::initializer_list<float> params) const
    {
        putIdamErrorModel(handle, model, static_cast<int>(params.size()), params.begin());
    }

    void dimension_model(int model, std::initializer_list<float> params) const
    {
        putIdamDimErrorModel(handle, 0, model, static_cast<int>(params.size()), params.begin());
    }

    int handle;
};

template <typename T> std::vector<T> as_vector(const char* data, size_t n)
{
    REQUIRE(data != nullptr);
    std::vector<T> values(n);
    memcpy(values.data(), data, n * sizeof(T));
    return values;
}

} // namespace

TEMPLATE_TEST_CASE("uncertainties are generated from the model, type and values they belong to", "[client][errors]", char,
                   short, int, long, long long, unsigned char, unsigned short, unsigned int, unsigned long,
                   unsigned long long, float, double)
{
    // The signal and the dimension differ in type and in model, so neither can stand in for the other
    using Other = std::conditional_t<std::is_same_v<TestType, double>, short, double>;
    using V = std::vector<TestType>;
    using W = std::vector<Other>;
    Block block;

    SECTION("symmetric") {
        block.signal(V{10, 20, 30});
        block.signal_model(ERROR_MODEL_DEFAULT, {1.0f, 0.5f});
        block.dimension(W{12, 14, 16, 18});
        block.dimension_model(ERROR_MODEL_DEFAULT, {2.0f, 0.25f});

        CHECK(as_vector<TestType>(getIdamError(block.handle), 3) == V{6, 11, 16});
        CHECK(getIdamErrorType(block.handle) == type_code<TestType>);
        CHECK(as_vector<TestType>(getIdamAsymmetricError(block.handle, 0), 3) == V{6, 11, 16});

        CHECK(as_vector<Other>(getIdamDimError(block.handle, 0), 4) ==
              W{static_cast<Other>(5), static_cast<Other>(5.5), static_cast<Other>(6), static_cast<Other>(6.5)});
        CHECK(getIdamDimErrorType(block.handle, 0) == type_code<Other>);
    }

    SECTION("asymmetric") {
        block.signal(W{4, 8, 12, 16, 20});
        block.signal_model(ERROR_MODEL_DEFAULT_ASYMMETRIC, {1.0f, 0.5f, 3.0f, 1.0f});
        block.dimension(V{12, 24, 36});
        block.dimension_model(ERROR_MODEL_DEFAULT_ASYMMETRIC, {2.0f, 0.25f, 1.0f, 0.5f});

        CHECK(as_vector<Other>(getIdamAsymmetricError(block.handle, 1), 5) == W{3, 5, 7, 9, 11});
        CHECK(as_vector<Other>(getIdamAsymmetricError(block.handle, 0), 5) == W{7, 11, 15, 19, 23});
        CHECK(getIdamErrorAsymmetry(block.handle) == 1);

        CHECK(as_vector<TestType>(getIdamDimAsymmetricError(block.handle, 0, 1), 3) == V{5, 8, 11});
        CHECK(as_vector<TestType>(getIdamDimAsymmetricError(block.handle, 0, 0), 3) == V{7, 13, 19});
        CHECK(getIdamDimErrorAsymmetry(block.handle, 0) == 1);
        CHECK(getIdamDimErrorType(block.handle, 0) == type_code<TestType>);
    }
}

TEST_CASE("a dimension with a model has uncertainties when the signal has none", "[client][errors]")
{
    Block block;
    block.signal(std::vector<float>{1, 2, 3});
    block.dimension(std::vector<float>{10, 20});
    block.dimension_model(ERROR_MODEL_DEFAULT, {1.0f, 0.1f});

    CHECK(as_vector<float>(getIdamDimError(block.handle, 0), 2) == std::vector<float>{2, 3});
    CHECK(as_vector<float>(getIdamError(block.handle), 3) == std::vector<float>{0, 0, 0});
}

TEST_CASE("the uncertainty of negative data is that of its magnitude", "[client][errors]")
{
    Block block;
    block.signal(std::vector<int>{-10, 0, 10});
    block.signal_model(ERROR_MODEL_DEFAULT, {1.0f, 0.5f});
    CHECK(as_vector<int>(getIdamError(block.handle), 3) == std::vector<int>{6, 1, 6});

    // UDA_TYPE_CHAR is signed, also where plain char is not
    Block bytes;
    bytes.signal(std::vector<signed char>{-10, 0, 10});
    bytes.signal_model(ERROR_MODEL_DEFAULT, {1.0f, 0.5f});
    bytes.dimension(std::vector<signed char>{-20, 20});
    bytes.dimension_model(ERROR_MODEL_DEFAULT, {1.0f, 0.5f});
    CHECK(as_vector<signed char>(getIdamError(bytes.handle), 3) == std::vector<signed char>{6, 1, 6});
    CHECK(as_vector<signed char>(getIdamDimError(bytes.handle, 0), 2) == std::vector<signed char>{11, 11});
}

TEST_CASE("an uncertainty outside the range of its type is limited to that range", "[client][errors]")
{
    Block block;
    block.signal(std::vector<unsigned char>{0, 100, 255});
    block.signal_model(ERROR_MODEL_DEFAULT, {-50.0f, 2.0f});
    block.dimension(std::vector<int>{1, 2});
    block.dimension_model(ERROR_MODEL_DEFAULT, {0.0f, 3.0e9f});

    CHECK(as_vector<unsigned char>(getIdamError(block.handle), 3) == std::vector<unsigned char>{0, 150, 255});
    const int most = std::numeric_limits<int>::max();
    CHECK(as_vector<int>(getIdamDimError(block.handle, 0), 2) == std::vector<int>{most, most});
}

TEST_CASE("a model that cannot be applied gives zero uncertainties", "[client][errors]")
{
    Block block;
    block.signal(std::vector<double>{1, 2, 3});
    block.signal_model(ERROR_MODEL_DEFAULT, {1.0f}); // needs two parameters
    block.dimension(std::vector<short>{1, 2, 3});
    block.dimension_model(ERROR_MODEL_DEFAULT_ASYMMETRIC, {1.0f, 1.0f}); // needs four

    CHECK(as_vector<double>(getIdamError(block.handle), 3) == std::vector<double>{0, 0, 0});
    CHECK(as_vector<short>(getIdamDimError(block.handle, 0), 3) == std::vector<short>{0, 0, 0});
}

TEST_CASE("without a random number library, synthetic data are the original data", "[client][errors]")
{
    Block block;
    block.signal(std::vector<int>{10, 20});
    block.signal_model(ERROR_MODEL_DEFAULT, {1.0f, 0.5f});
    block.dimension(std::vector<double>{4, 8});
    block.dimension_model(ERROR_MODEL_DEFAULT, {2.0f, 0.25f});
    udaSetProperty("get_synthetic");

    CHECK(as_vector<int>(getIdamData(block.handle), 2) == std::vector<int>{10, 20});
    CHECK(as_vector<double>(getIdamDimData(block.handle, 0), 2) == std::vector<double>{4, 8});
    CHECK(as_vector<int>(getIdamError(block.handle), 2) == std::vector<int>{6, 11});
    CHECK(as_vector<double>(getIdamDimError(block.handle, 0), 2) == std::vector<double>{3, 4});
}

// The errors generated for 64-bit axes, read as float. allocDim allocates the error arrays, as it does for a reply. The
// axis with symmetric errors follows one with asymmetric errors.
TEMPLATE_TEST_CASE("float accessors return the uncertainties generated for 64-bit axes", "[client][errors]", long long,
                   unsigned long long)
{
    const Block block;
    DATA_BLOCK* data_block = getIdamDataBlock(block.handle);
    data_block->rank = 2;
    data_block->dims = static_cast<DIMS*>(malloc(2 * sizeof(DIMS)));
    for (int i = 0; i < 2; ++i) {
        DIMS& dim = data_block->dims[i];
        initDimBlock(&dim);
        dim.data_type = type_code<TestType>;
        dim.dim_n = 3;
        dim.errasymmetry = i == 0;
    }
    REQUIRE(allocDim(data_block) == 0);
    const std::vector<TestType> values = {10, 20, 30};
    for (int i = 0; i < 2; ++i) {
        memcpy(data_block->dims[i].dim, values.data(), values.size() * sizeof(TestType));
    }
    const float asymmetric[] = {1.0f, 2.0f, 3.0f, 4.0f};
    const float symmetric[] = {1.0f, 2.0f};
    putIdamDimErrorModel(block.handle, 0, ERROR_MODEL_DEFAULT_ASYMMETRIC, 4, asymmetric);
    putIdamDimErrorModel(block.handle, 1, ERROR_MODEL_DEFAULT, 2, symmetric);

    const auto errors = [&](int dim, int above) {
        std::vector<float> result(3, -999.0f);
        getIdamFloatDimAsymmetricError(block.handle, dim, above, result.data());
        return result;
    };
    const std::vector<float> upper = {21, 41, 61};
    const std::vector<float> lower = {43, 83, 123};

    SECTION("asymmetric") {
        CHECK(errors(0, 1) == upper);
        CHECK(errors(0, 0) == lower);
    }
    SECTION("symmetric") {
        CHECK(data_block->dims[1].errlo == nullptr);
        CHECK(errors(1, 1) == upper);
        CHECK(errors(1, 0) == upper);
        std::vector<float> result(3, -999.0f);
        getIdamFloatDimError(block.handle, 1, result.data());
        CHECK(result == upper);
    }
}
