#include <catch2/catch_test_macros.hpp>

#include <clientserver/compressDim.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaTypes.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace {

// Owns the heap a DIMS points at for the duration of a test.
struct Dim {
    DIMS d{};

    template <typename T>
    Dim(int type, const std::vector<T>& values)
    {
        d.data_type = type;
        d.dim_n = static_cast<int>(values.size());
        d.dim = static_cast<char*>(malloc(values.size() * sizeof(T)));
        std::memcpy(d.dim, values.data(), values.size() * sizeof(T));
    }

    Dim() = default;
    Dim(const Dim&) = delete;
    Dim& operator=(const Dim&) = delete;

    ~Dim()
    {
        free(d.dim);
        free(d.sams);
        free(d.offs);
        free(d.ints);
    }

    // Simulate transmission of a compressed dimension: the receiver has the model but not the array.
    void drop_array()
    {
        free(d.dim);
        d.dim = nullptr;
    }

    template <typename T>
    std::vector<T> values() const
    {
        const T* p = reinterpret_cast<const T*>(d.dim);
        return std::vector<T>(p, p + d.dim_n);
    }
};

// Data producers, independent of how this test is compiled: t0 + i*dt with the product rounded first
// (numpy, IDL, C without contraction), and the fused form.
template <typename T>
std::vector<T> unfused_producer(T t0, T dt, int n)
{
    std::vector<T> v(n);
    for (int i = 0; i < n; ++i) {
        volatile T product = static_cast<T>(i) * dt;
        v[i] = t0 + product;
    }
    return v;
}

template <typename T>
std::vector<T> fused_producer(T t0, T dt, int n)
{
    std::vector<T> v(n);
    for (int i = 0; i < n; ++i) {
        v[i] = std::fma(static_cast<T>(i), dt, t0);
    }
    return v;
}

template <typename T>
bool bitwise_equal(const std::vector<T>& a, const std::vector<T>& b)
{
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0;
}

// Round trip through compress/decompress and require bit-identical output.
template <typename T>
void require_lossless_round_trip(int type, const std::vector<T>& original, int method = UDA_DIM_METHOD_LINEAR)
{
    Dim dim(type, original);
    REQUIRE(compressDim(&dim.d) == 0);
    REQUIRE(dim.d.compressed == 1);
    REQUIRE(dim.d.method == method);
    dim.drop_array();
    REQUIRE(uncompressDim(&dim.d) == 0);
    REQUIRE(bitwise_equal(dim.values<T>(), original));
}

template <typename T>
void require_not_compressed(int type, const std::vector<T>& original, int protocol = UDA_PROTOCOL_VERSION_LOSSLESS_DIMS)
{
    Dim dim(type, original);
    REQUIRE(compressDimForProtocol(&dim.d, protocol) == 1);
    REQUIRE(dim.d.compressed == 0);
    REQUIRE(bitwise_equal(dim.values<T>(), original));
}

// The decoder shipped in clients older than UDA_PROTOCOL_VERSION_LOSSLESS_DIMS.
template <typename T>
std::vector<T> legacy_decode(const DIMS& d)
{
    std::vector<T> out(d.dim_n);
    T d0 = (T)d.dim0;
    T diff = (T)d.diff;
    out[0] = d0;
    for (int i = 1; i < d.dim_n; i++) {
        out[i] = out[i - 1] + diff;
    }
    return out;
}

} // namespace

TEST_CASE("Regular dimensions round trip losslessly", "[compressDim]")
{
    SECTION("ascending int index") {
        std::vector<int> v(1000);
        for (int i = 0; i < 1000; ++i) v[i] = i;
        require_lossless_round_trip(UDA_TYPE_INT, v);
    }
    SECTION("descending unsigned int") {
        require_lossless_round_trip<unsigned int>(UDA_TYPE_UNSIGNED_INT, {10, 9, 8, 7, 6});
    }
    SECTION("descending double") {
        require_lossless_round_trip<double>(UDA_TYPE_DOUBLE, {3, 2, 1, 0});
    }
    SECTION("double timebase built as t0 + i*dt") {
        require_lossless_round_trip(UDA_TYPE_DOUBLE, unfused_producer(-0.1, 1e-6, 2000000));
    }
    SECTION("double timebase built with fma") {
        require_lossless_round_trip(UDA_TYPE_DOUBLE, fused_producer(-0.1, 1e-6, 2000000), UDA_DIM_METHOD_LINEAR_FMA);
    }
    SECTION("float timebase built in float arithmetic") {
        require_lossless_round_trip(UDA_TYPE_FLOAT, unfused_producer(-0.05f, 2e-6f, 500000));
    }
    SECTION("linspace style: last element pinned to the stop value") {
        const double start = 0.0123;
        const double stop = 1.5;
        const int n = 300001;
        auto v = unfused_producer(start, (stop - start) / (n - 1), n);
        v[n - 1] = stop;
        require_lossless_round_trip(UDA_TYPE_DOUBLE, v);
    }
    SECTION("double timebase 0..10s at 1us") {
        std::vector<double> v(10000001);
        for (int i = 0; i < (int)v.size(); ++i) v[i] = i * 1e-6;
        require_lossless_round_trip(UDA_TYPE_DOUBLE, v);
    }
    SECTION("exactly representable float step") {
        std::vector<float> v(4096);
        for (int i = 0; i < 4096; ++i) v[i] = i * 0.25f;
        require_lossless_round_trip(UDA_TYPE_FLOAT, v);
    }
    SECTION("64-bit integers within 2^53") {
        std::vector<int64_t> v(100);
        for (int i = 0; i < 100; ++i) v[i] = (int64_t(1) << 52) + 7 * i;
        require_lossless_round_trip(UDA_TYPE_LONG64, v);
    }
}

TEST_CASE("Irregular or unrepresentable dimensions are not compressed", "[compressDim]")
{
    SECTION("NaN element") {
        require_not_compressed<double>(UDA_TYPE_DOUBLE, {0, 1, NAN, 3, 4, 5});
    }
    SECTION("infinite element") {
        require_not_compressed<double>(UDA_TYPE_DOUBLE, {0, 1, 2, INFINITY});
    }
    SECTION("slow quadratic drift") {
        std::vector<double> v(1000000);
        for (int i = 0; i < (int)v.size(); ++i) v[i] = i * 1e-9 * (1 + i * 1e-9);
        require_not_compressed(UDA_TYPE_DOUBLE, v);
    }
    SECTION("nanosecond epoch timestamps exceed 2^53") {
        std::vector<int64_t> v(10);
        for (int i = 0; i < 10; ++i) v[i] = INT64_C(1764633600123456789) + 1001 * i;
        require_not_compressed(UDA_TYPE_LONG64, v);
        std::vector<long> l(v.begin(), v.end());
        require_not_compressed(UDA_TYPE_LONG, l);
    }
    SECTION("float accumulated by repeated addition drifts from any linear model") {
        std::vector<float> v(200000);
        float t = 0.0f;
        for (float& x : v) { x = t; t += 1e-4f; }
        require_not_compressed(UDA_TYPE_FLOAT, v);
    }
    SECTION("one element perturbed by an ulp") {
        auto v = unfused_producer(0.0, 1e-3, 1000);
        v[500] = std::nextafter(v[500], 1.0);
        require_not_compressed(UDA_TYPE_DOUBLE, v);
    }
    SECTION("constant values") {
        require_not_compressed<int>(UDA_TYPE_INT, {5, 5, 5, 5});
    }
    SECTION("too short") {
        require_not_compressed<int>(UDA_TYPE_INT, {1, 2});
    }
    SECTION("integer step change") {
        require_not_compressed<int>(UDA_TYPE_INT, {0, 1, 2, 4});
    }
}

TEST_CASE("Legacy clients only receive dimensions their decoder reproduces exactly", "[compressDim]")
{
    const int legacy = UDA_PROTOCOL_VERSION_LOSSLESS_DIMS - 1;

    SECTION("ascending int index is still compressed and decodes exactly") {
        std::vector<int> v(1000);
        for (int i = 0; i < 1000; ++i) v[i] = 5 + 3 * i;
        Dim dim(UDA_TYPE_INT, v);
        REQUIRE(compressDimForProtocol(&dim.d, legacy) == 0);
        REQUIRE(legacy_decode<int>(dim.d) == v);
    }
    SECTION("descending unsigned is not compressed") {
        require_not_compressed<unsigned int>(UDA_TYPE_UNSIGNED_INT, {10, 9, 8, 7, 6}, legacy);
    }
    SECTION("fma-produced data is never sent as method 4") {
        auto v = fused_producer(-0.1, 1e-6, 1000);
        Dim dim(UDA_TYPE_DOUBLE, v);
        if (compressDimForProtocol(&dim.d, legacy) == 0) {
            REQUIRE(dim.d.method == UDA_DIM_METHOD_LINEAR);
            REQUIRE(legacy_decode<double>(dim.d) == v);
        }
    }
    SECTION("64-bit types are not compressed") {
        require_not_compressed<int64_t>(UDA_TYPE_LONG64, {0, 1, 2, 3}, legacy);
        require_not_compressed<uint64_t>(UDA_TYPE_UNSIGNED_LONG64, {0, 1, 2, 3}, legacy);
    }
    SECTION("double data that cumulative addition cannot reproduce is not compressed") {
        auto v = unfused_producer(-0.1, 1e-6, 100000);
        Dim modern(UDA_TYPE_DOUBLE, v);
        REQUIRE(compressDim(&modern.d) == 0);
        require_not_compressed(UDA_TYPE_DOUBLE, v, legacy);
    }
}

TEST_CASE("Linear methods reconstruct with a fixed rounding model", "[compressDim]")
{
    Dim dim;
    dim.d.data_type = UDA_TYPE_DOUBLE;
    dim.d.dim_n = 1000;
    dim.d.compressed = 1;
    dim.d.dim0 = 0.1;
    dim.d.diff = 0.3;

    SECTION("method 0 rounds the product before adding") {
        dim.d.method = UDA_DIM_METHOD_LINEAR;
        REQUIRE(uncompressDim(&dim.d) == 0);
        REQUIRE(bitwise_equal(dim.values<double>(), unfused_producer(0.1, 0.3, 1000)));
    }
    SECTION("method 4 is a fused multiply-add") {
        dim.d.method = UDA_DIM_METHOD_LINEAR_FMA;
        REQUIRE(uncompressDim(&dim.d) == 0);
        REQUIRE(bitwise_equal(dim.values<double>(), fused_producer(0.1, 0.3, 1000)));
    }
    SECTION("the two models differ for these inputs, so the method choice is meaningful") {
        REQUIRE_FALSE(bitwise_equal(unfused_producer(0.1, 0.3, 1000), fused_producer(0.1, 0.3, 1000)));
    }
}

TEST_CASE("Plugin index dimensions decode as before", "[compressDim]")
{
    Dim dim;
    dim.d.data_type = UDA_TYPE_UNSIGNED_INT;
    dim.d.dim_n = 5;
    dim.d.compressed = 1;
    dim.d.dim0 = 0.0;
    dim.d.diff = 1.0;
    REQUIRE(uncompressDim(&dim.d) == 0);
    REQUIRE(dim.values<unsigned int>() == std::vector<unsigned int>{0, 1, 2, 3, 4});
}

TEST_CASE("Multi-domain models are validated against the dimension length", "[compressDim]")
{
    auto make = [](Dim& dim, std::vector<int> sams, std::vector<double> offs, std::vector<double> ints, int n) {
        dim.d.data_type = UDA_TYPE_DOUBLE;
        dim.d.dim_n = n;
        dim.d.compressed = 1;
        dim.d.method = 1;
        dim.d.udoms = static_cast<unsigned int>(sams.size());
        dim.d.sams = static_cast<int*>(malloc(sams.size() * sizeof(int)));
        dim.d.offs = static_cast<char*>(malloc(offs.size() * sizeof(double)));
        dim.d.ints = static_cast<char*>(malloc(ints.size() * sizeof(double)));
        std::memcpy(dim.d.sams, sams.data(), sams.size() * sizeof(int));
        std::memcpy(dim.d.offs, offs.data(), offs.size() * sizeof(double));
        std::memcpy(dim.d.ints, ints.data(), ints.size() * sizeof(double));
    };

    SECTION("consistent model decodes with fma per domain") {
        Dim dim;
        make(dim, {3, 2}, {0.0, 10.0}, {0.1, 0.5}, 5);
        REQUIRE(uncompressDim(&dim.d) == 0);
        auto out = dim.values<double>();
        REQUIRE(out[0] == 0.0);
        REQUIRE(out[2] == std::fma(2.0, 0.1, 0.0));
        REQUIRE(out[3] == 10.0);
        REQUIRE(out[4] == 10.5);
    }
    SECTION("domain lengths exceeding dim_n are rejected") {
        Dim dim;
        make(dim, {3, 4}, {0.0, 10.0}, {0.1, 0.5}, 5);
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("domain lengths short of dim_n are rejected") {
        Dim dim;
        make(dim, {3}, {0.0}, {0.1}, 5);
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("negative domain length is rejected") {
        Dim dim;
        make(dim, {-1, 6}, {0.0, 1.0}, {0.1, 0.1}, 5);
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
}

TEST_CASE("Other malformed models are rejected", "[compressDim]")
{
    Dim dim;
    dim.d.data_type = UDA_TYPE_DOUBLE;
    dim.d.dim_n = 4;
    dim.d.compressed = 1;

    SECTION("method 2 with more domains than elements") {
        dim.d.method = 2;
        dim.d.udoms = 8;
        dim.d.offs = static_cast<char*>(calloc(8, sizeof(double)));
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("method 3 without interval array") {
        dim.d.method = 3;
        dim.d.udoms = 4;
        dim.d.offs = static_cast<char*>(calloc(1, sizeof(double)));
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("unknown method") {
        dim.d.method = 7;
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_UNKNOWN_METHOD);
    }
    SECTION("negative length") {
        dim.d.dim_n = -1;
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("unknown type") {
        dim.d.data_type = UDA_TYPE_STRING;
        REQUIRE(uncompressDim(&dim.d) == UNKNOWN_DATA_TYPE);
    }
}

TEST_CASE("expandDim discards the compression model", "[compressDim]")
{
    Dim dim;
    dim.d.data_type = UDA_TYPE_INT;
    dim.d.dim_n = 3;
    dim.d.compressed = 1;
    dim.d.method = 3;
    dim.d.udoms = 3;
    dim.d.offs = static_cast<char*>(malloc(sizeof(int)));
    dim.d.ints = static_cast<char*>(malloc(sizeof(int)));
    *reinterpret_cast<int*>(dim.d.offs) = 4;
    *reinterpret_cast<int*>(dim.d.ints) = -2;

    REQUIRE(expandDim(&dim.d) == 0);
    REQUIRE(dim.d.compressed == 0);
    REQUIRE(dim.d.method == 0);
    REQUIRE(dim.d.udoms == 0);
    REQUIRE(dim.d.offs == nullptr);
    REQUIRE(dim.d.ints == nullptr);
    REQUIRE(dim.values<int>() == std::vector<int>{4, 2, 0});
}

TEST_CASE("Client compressDim choice is applied before and during send", "[compressDim]")
{
    std::vector<double> regular = {0.0, 0.5, 1.0, 1.5};

    auto* data_block = static_cast<DATA_BLOCK*>(calloc(1, sizeof(DATA_BLOCK)));
    DIMS dims[2]{};
    data_block->rank = 2;
    data_block->dims = dims;
    data_block->client_block.compressDim = COMPRESS_DIM;

    // dims[0]: a regular array the server would normally compress
    dims[0].data_type = UDA_TYPE_DOUBLE;
    dims[0].dim_n = 4;
    dims[0].dim = static_cast<char*>(malloc(4 * sizeof(double)));
    std::memcpy(dims[0].dim, regular.data(), 4 * sizeof(double));

    // dims[1]: a plugin supplied index, already compressed with no array
    dims[1].data_type = UDA_TYPE_INT;
    dims[1].dim_n = 4;
    dims[1].compressed = 1;
    dims[1].dim0 = 0.0;
    dims[1].diff = 1.0;

    SECTION("default: plugin model validated, regular array compressed") {
        REQUIRE(prepareDimsForClient(data_block) == 0);
        REQUIRE(dims[1].compressed == 1);
        compressDimsForSend(data_block, UDA_PROTOCOL_VERSION_LOSSLESS_DIMS);
        REQUIRE(dims[0].compressed == 1);
        REQUIRE(dims[1].compressed == 1);
    }
    SECTION("compressDim = 0: plain arrays only") {
        data_block->client_block.compressDim = 0;
        REQUIRE(prepareDimsForClient(data_block) == 0);
        compressDimsForSend(data_block, UDA_PROTOCOL_VERSION_LOSSLESS_DIMS);
        REQUIRE(dims[0].compressed == 0);
        REQUIRE(dims[1].compressed == 0);
        REQUIRE(dims[1].dim != nullptr);
        const int* idx = reinterpret_cast<const int*>(dims[1].dim);
        REQUIRE(std::vector<int>(idx, idx + 4) == std::vector<int>{0, 1, 2, 3});
    }
    SECTION("invalid plugin model is reported before sending, either way") {
        dims[1].method = 2;          // explicit values, but no offs array
        dims[1].udoms = 4;
        REQUIRE(prepareDimsForClient(data_block) == UNCOMPRESS_INVALID_MODEL);
        data_block->client_block.compressDim = 0;
        REQUIRE(prepareDimsForClient(data_block) == UNCOMPRESS_INVALID_MODEL);
        REQUIRE(dims[1].compressed == 1);    // left untouched on failure
    }

    free(dims[0].dim);
    free(dims[1].dim);
    free(data_block);
}

TEST_CASE("Models producing values outside the dimension type are rejected", "[compressDim]")
{
    Dim dim;
    dim.d.compressed = 1;
    dim.d.method = UDA_DIM_METHOD_LINEAR;

    SECTION("non-finite origin") {
        dim.d.data_type = UDA_TYPE_DOUBLE;
        dim.d.dim_n = 4;
        dim.d.dim0 = NAN;
        dim.d.diff = 1.0;
        REQUIRE(validateDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("non-finite step") {
        dim.d.data_type = UDA_TYPE_INT;
        dim.d.dim_n = 4;
        dim.d.dim0 = 0.0;
        dim.d.diff = INFINITY;
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("integer end point past the type's maximum") {
        dim.d.data_type = UDA_TYPE_SHORT;
        dim.d.dim_n = 100;
        dim.d.dim0 = 32000.0;
        dim.d.diff = 10.0;
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("negative values for an unsigned type") {
        dim.d.data_type = UDA_TYPE_UNSIGNED_INT;
        dim.d.dim_n = 5;
        dim.d.dim0 = 2.0;
        dim.d.diff = -1.0;
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("descending unsigned that stays in range is valid") {
        dim.d.data_type = UDA_TYPE_UNSIGNED_INT;
        dim.d.dim_n = 5;
        dim.d.dim0 = 4.0;
        dim.d.diff = -1.0;
        REQUIRE(uncompressDim(&dim.d) == 0);
        REQUIRE(dim.values<unsigned int>() == std::vector<unsigned int>{4, 3, 2, 1, 0});
    }
    SECTION("origin outside float range") {
        dim.d.data_type = UDA_TYPE_FLOAT;
        dim.d.dim_n = 4;
        dim.d.dim0 = 1e300;
        dim.d.diff = 1.0;
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("integer domain end point past the type's maximum") {
        dim.d.data_type = UDA_TYPE_CHAR;
        dim.d.dim_n = 3;
        dim.d.method = 3;
        dim.d.udoms = 3;
        dim.d.offs = static_cast<char*>(malloc(1));
        dim.d.ints = static_cast<char*>(malloc(1));
        dim.d.offs[0] = 120;
        dim.d.ints[0] = 5;
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
}
