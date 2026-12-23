#include <catch2/catch_test_macros.hpp>

#include <clientserver/compressDimInternal.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaTypes.h>

#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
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
void require_not_compressed(int type, const std::vector<T>& original, int protocol = 11)
{
    Dim dim(type, original);
    REQUIRE(compressDimForProtocol(&dim.d, protocol) == 1);
    REQUIRE(dim.d.compressed == 0);
    REQUIRE(bitwise_equal(dim.values<T>(), original));
}

// The decoder shipped in clients older than protocol 11.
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
        if constexpr (sizeof(long) == 8) {      // LLP64 (Windows) has a 32-bit long: the values would be truncated
            std::vector<long> l(v.begin(), v.end());
            require_not_compressed(UDA_TYPE_LONG, l);
        } else {
            // long is 32 bits: irregular values at the top of the type must not compress ...
            const std::vector<long> irregular = {INT32_MAX - 10, INT32_MAX - 7, INT32_MAX - 3, INT32_MAX - 2, INT32_MAX};
            require_not_compressed(UDA_TYPE_LONG, irregular);
            // ... and a small regular sequence must round trip exactly
            require_lossless_round_trip(UDA_TYPE_LONG, std::vector<long>{10, 20, 30, 40, 50});
        }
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
    SECTION("too short") {
        require_not_compressed<int>(UDA_TYPE_INT, {1, 2});
    }
    SECTION("integer step change") {
        require_not_compressed<int>(UDA_TYPE_INT, {0, 1, 2, 4});
    }
}

namespace {

// Whatever the encoder decides, the receiver must accept the dimension and end up with the same bits. Returns whether a
// model was sent.
template <typename T>
bool receiver_gets_same_bits(int type, const std::vector<T>& v, int protocol)
{
    Dim dim(type, v);
    const bool compressed = compressDimForProtocol(&dim.d, protocol) == 0;
    REQUIRE(compressed == (dim.d.compressed == 1));
    if (compressed) {
        CAPTURE(dim.d.method, dim.d.dim0, dim.d.diff);
        dim.drop_array();
        REQUIRE(validateDim(&dim.d) == 0);
        REQUIRE(uncompressDim(&dim.d) == 0);
    }
    REQUIRE(bitwise_equal(dim.values<T>(), v));
    return compressed;
}

template <typename T>
void require_limits_survive(int type)
{
    constexpr T top = std::numeric_limits<T>::max();
    constexpr T tiny = std::numeric_limits<T>::denorm_min();
    constexpr T smallest_normal = std::numeric_limits<T>::min();
    constexpr T inf = std::numeric_limits<T>::infinity();
    constexpr T nan = std::numeric_limits<T>::quiet_NaN();
    const T below_top = std::nextafter(top, T(0));

    const std::vector<std::vector<T>> axes = {
        // the limits of the type
        {-top, T(0), top}, {top, T(0), -top}, {T(0), top / 2, top}, {top, top / 2, T(0)}, {-top, -top / 2, T(0)},
        {-top, -top / 2, T(0), top / 2, top}, {top, top / 2, T(0), -top / 2, -top}, {top / 4, top / 2, top},
        {below_top, below_top, top}, {top, below_top, below_top}, {-top, -top / 3, top / 3, top},
        // constant
        {top, top, top, top}, {-top, -top, -top}, {T(0), T(0), T(0)}, {T(-0.0), T(-0.0), T(-0.0)}, {tiny, tiny, tiny},
        {T(5), T(5), T(5), T(5)}, {-smallest_normal, -smallest_normal, -smallest_normal},
        // signed zeros
        {T(-0.0), T(1), T(2)}, {T(0), T(1), T(2)}, {T(-1), T(-0.0), T(1)}, {T(1), T(-0.0), T(-1)}, {T(-0.0), T(0), T(0)},
        // denormals
        {T(0), tiny, 2 * tiny, 3 * tiny}, {3 * tiny, 2 * tiny, tiny, T(0)}, {3 * tiny, 2 * tiny, tiny, T(-0.0)},
        {smallest_normal, smallest_normal - tiny, smallest_normal - 2 * tiny}, {-tiny, T(0), tiny},
        // not finite
        {inf, inf, inf}, {-inf, T(0), inf}, {T(0), T(1), inf}, {-inf, T(1), T(2)}, {nan, nan, nan}, {T(0), nan, T(2)},
        {T(0), T(1), nan},
        // descending
        {T(3), T(2), T(1), T(0), T(-1)}, {T(0.3), T(0.2), T(0.1)},
    };
    for (size_t k = 0; k < axes.size(); ++k) {
        for (int protocol : {10, 11}) {
            CAPTURE(k, protocol);
            const bool compressed = receiver_gets_same_bits(type, axes[k], protocol);
            for (T x : axes[k]) {
                if (!std::isfinite(x)) {
                    REQUIRE_FALSE(compressed);
                }
            }
        }
    }

    // Axes that end at, or an ulp or two either side of, the largest value, from several origins and lengths
    for (int n : {3, 4, 5, 7, 10, 33, 100}) {
        for (T first : {-top, -top / 2, T(0), T(1), top / 128, top / 3, top / 2}) {
            T last = top;
            for (int ulps = 0; ulps < 3; ++ulps, last = std::nextafter(last, T(0))) {
                const T step = last / T(n - 1) - first / T(n - 1);
                for (bool descending : {false, true}) {
                    std::vector<T> v(n);
                    for (int i = 0; i < n; ++i) {
                        const T x = std::fma(T(i), step, first);
                        v[descending ? n - 1 - i : i] = std::isfinite(x) ? x : top;
                    }
                    v[descending ? 0 : n - 1] = last;
                    for (int protocol : {10, 11}) {
                        CAPTURE(n, first, ulps, descending, protocol);
                        receiver_gets_same_bits(type, v, protocol);
                    }
                }
            }
        }
    }
}

} // namespace

TEST_CASE("A model the receiver would refuse is never sent", "[compressDim]")
{
    SECTION("float: the end point rounds to the largest float but passes it in the receiver's double check") {
        const std::vector<float> v = {0x1.47ae12p+121f, 0x1.028f5cp+127f, 0x1.fffffep+127f};
        for (int protocol : {10, 11}) {
            receiver_gets_same_bits(UDA_TYPE_FLOAT, v, protocol);
        }
    }
    SECTION("double: a fused model is exact but its product overflows in the receiver's check") {
        const std::vector<double> v = {-DBL_MAX, 0.0, DBL_MAX};
        require_not_compressed(UDA_TYPE_DOUBLE, v);
        require_not_compressed(UDA_TYPE_DOUBLE, v, 10);
    }
    SECTION("an axis that reaches the limit and passes the check is still compressed") {
        require_lossless_round_trip<float>(UDA_TYPE_FLOAT, {0.0f, FLT_MAX / 2, FLT_MAX});
        require_lossless_round_trip<double>(UDA_TYPE_DOUBLE, {0.0, DBL_MAX / 2, DBL_MAX});
    }
}

TEST_CASE("Floating point axes at the limits of the type arrive unchanged", "[compressDim]")
{
    SECTION("float") { require_limits_survive<float>(UDA_TYPE_FLOAT); }
    SECTION("double") { require_limits_survive<double>(UDA_TYPE_DOUBLE); }
}

TEST_CASE("Legacy clients only receive dimensions their decoder reproduces exactly", "[compressDim]")
{
    const int legacy = 10;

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

namespace {

// The compression decision of releases before 2.10, copied for comparison (the old code is not linked): a dimension of
// more than three elements whose successive differences agree to within the type's precision, and are at least five
// times it (so that a constant integer dimension, with precision zero, qualified and a descending one did not).
template <typename T>
struct OldRelease {
    static constexpr T precision() { return 0; }
};
template <>
struct OldRelease<float> {
    static constexpr float precision() { return FLT_EPSILON; }
};
template <>
struct OldRelease<double> {
    static constexpr double precision() { return DBL_EPSILON; }
};

struct OldModel {
    bool compressed = false;
    double dim0 = 0;
    double diff = 0;
};

template <typename T>
OldModel old_release_compress(const std::vector<T>& v)
{
    OldModel model;
    const int ndata = static_cast<int>(v.size());
    if (ndata <= 3) {
        return model;
    }
    T prev_diff = v[1] - v[0];
    double mean_diff = (v[ndata - 1] - v[0]) / (ndata - 1);
    T precision = OldRelease<T>::precision();
    for (int i = 1; i < ndata; i++) {
        T diff = v[i] - v[i - 1];
        if (diff < 5 * precision) {
            return model;
        }
        T abs_diff = diff < prev_diff ? (prev_diff - diff) : (diff - prev_diff);
        if (abs_diff > precision) {
            return model;
        }
        prev_diff = diff;
    }
    model.compressed = true;
    model.dim0 = v[0];
    model.diff = mean_diff;
    return model;
}

// What a client older than protocol 11 builds from a method 0 model: the decoder of those releases. The step is
// converted through int64_t for the integer types, because a negative step for an unsigned type is out of range for the
// direct conversion from double (those releases relied on the platform to wrap it).
template <typename T>
std::vector<T> old_decode(double dim0, double diff, size_t n)
{
    using Wide = std::conditional_t<std::is_integral_v<T>, int64_t, T>;
    const T step = static_cast<T>(static_cast<Wide>(diff));
    std::vector<T> out(n);
    out[0] = static_cast<T>(static_cast<Wide>(dim0));
    for (size_t i = 1; i < n; ++i) {
        out[i] = static_cast<T>(out[i - 1] + step);
    }
    return out;
}

// Dimensions of one type: constant, ascending, descending, around zero and at the ends of the range, of 3 to 10
// elements, plus irregular ones. old_release_compress does its arithmetic in the dimension's own type, so the
// generated dimensions stay where that cannot overflow: steps of at most 3 in magnitude, at most 10 elements, and
// values no nearer the ends of a 64-bit type than 2^62.
template <typename T>
std::vector<std::vector<T>> generated_dimensions()
{
    std::vector<std::vector<T>> all;
    const int64_t first_values[] = {-7, -5, -2, 0, 3, 100, INT32_MAX - 6, -static_cast<int64_t>(INT32_MAX) + 1,
                                    INT64_C(1) << 33, -(INT64_C(1) << 33), (INT64_C(1) << 53) - 12, (INT64_C(1) << 62) - 9};
    const int64_t steps[] = {0, 1, 3, -1, -3};
    auto representable = [](int64_t x) {
        if constexpr (std::is_integral_v<T>) {
            if constexpr (sizeof(T) < 8) {
                return x >= static_cast<int64_t>(std::numeric_limits<T>::lowest())
                       && x <= static_cast<int64_t>(std::numeric_limits<T>::max());
            } else {
                return std::is_signed_v<T> || x >= 0;
            }
        } else {
            return true;
        }
    };
    for (int64_t first : first_values) {
        for (int64_t step : steps) {
            for (int n : {3, 4, 5, 10}) {
                const int64_t last_offset = (n - 1) * step;
                if ((last_offset > 0 && first > INT64_MAX - last_offset)
                    || (last_offset < 0 && first < INT64_MIN - last_offset)) {
                    continue;
                }
                std::vector<T> v;
                bool ok = true;
                for (int i = 0; i < n && ok; ++i) {
                    const int64_t x = first + i * step;
                    ok = representable(x);
                    if (ok) {
                        v.push_back(static_cast<T>(x));
                    }
                }
                if (ok) {
                    all.push_back(v);
                }
            }
        }
    }
    if constexpr (std::is_floating_point_v<T>) {
        for (double first : {-2.5, 0.0, 1.0, 1e-3}) {
            for (double step : {0.0, 0.5, -0.5, 1e-3, 1e-12}) {
                for (int n : {3, 4, 5, 10}) {
                    std::vector<T> v;
                    for (int i = 0; i < n; ++i) {
                        v.push_back(static_cast<T>(first + i * step));
                    }
                    all.push_back(v);
                }
            }
        }
    }
    all.push_back({1, 2, 4, 8});
    all.push_back({0, 0, 1, 1, 1});
    return all;
}

// For every generated dimension that releases before 2.10 sent as a model: a client of those releases must be left
// holding the values it held then (where that release itself reproduced the array). Returns how many were compared.
//
// The copy of the old predicate models CHAR as signed char; a server of those releases on a platform whose plain char
// is unsigned decided differently (filed separately, not modelled here).
template <typename T>
int compare_with_old_release(int type)
{
    int compared = 0;
    for (const auto& v : generated_dimensions<T>()) {
        const OldModel before = old_release_compress(v);
        if (!before.compressed) {
            continue;
        }
        REQUIRE(v.size() >= 4);     // the old release compresses only above three elements
        ++compared;
        const auto old_view = old_decode<T>(before.dim0, before.diff, v.size());

        Dim dim(type, v);
        DATA_BLOCK block{};
        block.rank = 1;
        block.dims = &dim.d;
        block.client_block.compressDim = COMPRESS_DIM;
        std::vector<T> new_view;
        {
            // the whole send preparation for a client older than protocol 11: compression, and the type an array
            // with values beyond 32 bits is sent as
            DimSendScope scope(&block, 10);
            REQUIRE(scope.error() == 0);
            if (dim.d.compressed == 1) {
                REQUIRE(dim.d.method == 0);
                new_view = old_decode<T>(dim.d.dim0, dim.d.diff, v.size());
            } else {
                const bool relabelled_wide = dim.d.data_type != type;
                REQUIRE((!relabelled_wide || dim.d.data_type == UDA_TYPE_LONG64
                         || dim.d.data_type == UDA_TYPE_UNSIGNED_LONG64));
                const T* sent = reinterpret_cast<const T*>(dim.d.dim);
                new_view.assign(sent, sent + v.size());
                // a native long is received through its low 32 bits, zero extended; a 64-bit array is received whole
                if (!relabelled_wide && (type == UDA_TYPE_LONG || type == UDA_TYPE_UNSIGNED_LONG)) {
                    for (T& x : new_view) {
                        x = static_cast<T>(static_cast<uint32_t>(x));
                    }
                }
            }
        }
        if (old_view == v) {
            INFO("type " << type << " first " << +v[0] << " n " << v.size());
            CHECK(new_view == v);
        }
    }
    return compared;
}

template <typename T>
void require_constant_sent_as_model(int type, T value)
{
    const std::vector<T> v(6, value);
    require_lossless_round_trip(type, v);
    {
        Dim dim(type, v);
        REQUIRE(compressDim(&dim.d) == 0);
        REQUIRE(dim.d.diff == 0.0);
        REQUIRE(dim.d.dim0 == static_cast<double>(value));
    }
    // and to a client older than protocol 11, as the method 0 model its decoder rebuilds
    Dim legacy(type, v);
    REQUIRE(compressDimForProtocol(&legacy.d, 10) == 0);
    REQUIRE(legacy.d.method == 0);
    REQUIRE(legacy.d.diff == 0.0);
    REQUIRE(legacy_decode<T>(legacy.d) == v);
}

// What goes out for a constant dimension to a peer of the given protocol: a model, or the array (whose type is the
// 64-bit one if the values do not fit a native long's 32 bits).
template <typename T>
void require_constant_wire_form(int type, T value, bool model, int wire_type)
{
    const std::vector<T> v(5, value);
    for (int protocol : {10, 11}) {
        Dim dim(type, v);
        DATA_BLOCK block{};
        block.rank = 1;
        block.dims = &dim.d;
        block.client_block.compressDim = COMPRESS_DIM;
        DimSendScope scope(&block, protocol);
        REQUIRE(scope.error() == 0);
        INFO("type " << type << " value " << static_cast<double>(value) << " protocol " << protocol);
        REQUIRE((dim.d.compressed == 1) == model);
        REQUIRE(dim.d.data_type == (model ? type : wire_type));
        if (!model) {
            const T* sent = reinterpret_cast<const T*>(dim.d.dim);
            REQUIRE(std::vector<T>(sent, sent + v.size()) == v);
        }
    }
}

} // namespace

TEST_CASE("A constant integer dimension is sent as a model, as releases before 2.10 sent it", "[compressDim][legacy]")
{
    SECTION("short") { require_constant_sent_as_model<short>(UDA_TYPE_SHORT, -7); }
    SECTION("int") { require_constant_sent_as_model<int>(UDA_TYPE_INT, -7); }
    SECTION("long, negative") { require_constant_sent_as_model<long>(UDA_TYPE_LONG, -7); }
    SECTION("long, zero") { require_constant_sent_as_model<long>(UDA_TYPE_LONG, 0); }
    SECTION("long, positive") { require_constant_sent_as_model<long>(UDA_TYPE_LONG, 7); }
    SECTION("unsigned short") { require_constant_sent_as_model<unsigned short>(UDA_TYPE_UNSIGNED_SHORT, 7); }
    SECTION("unsigned int") { require_constant_sent_as_model<unsigned int>(UDA_TYPE_UNSIGNED_INT, 7); }
    SECTION("unsigned long") { require_constant_sent_as_model<unsigned long>(UDA_TYPE_UNSIGNED_LONG, 7); }
    SECTION("unsigned char") { require_constant_sent_as_model<unsigned char>(UDA_TYPE_UNSIGNED_CHAR, 7); }
    SECTION("signed char") {
        // current clients only: a legacy peer is not sent a model for this type
        const std::vector<signed char> v(6, -7);
        require_lossless_round_trip(UDA_TYPE_CHAR, v);
        require_not_compressed<signed char>(UDA_TYPE_CHAR, v, 10);
    }
    SECTION("64-bit types are sent as an array to a legacy client") {
        require_not_compressed<int64_t>(UDA_TYPE_LONG64, std::vector<int64_t>(6, -7), 10);
        require_not_compressed<uint64_t>(UDA_TYPE_UNSIGNED_LONG64, std::vector<uint64_t>(6, 7), 10);
    }
    SECTION("the length is the same as for any other regular dimension: three elements or more") {
        require_lossless_round_trip<long>(UDA_TYPE_LONG, {-7, -7, -7});
        require_not_compressed<long>(UDA_TYPE_LONG, {-7, -7});
    }
    SECTION("beyond 2^53 a constant is not representable as a model") {
        require_not_compressed<int64_t>(UDA_TYPE_LONG64, std::vector<int64_t>(5, (INT64_C(1) << 53) + 2));
    }
    SECTION("a native long constant is a model only if its value fits the 32 bits the type travels as") {
        // Not for a value beyond that: a client whose long is 4 bytes refuses such a model, and the array goes out as the
        // 64-bit type, which every client reads. (Needs an 8-byte long to hold the values.)
        if constexpr (sizeof(long) == 8) {
            constexpr long lo = INT32_MIN;
            constexpr long hi = INT32_MAX;
            require_constant_wire_form<long>(UDA_TYPE_LONG, lo, true, UDA_TYPE_LONG);
            require_constant_wire_form<long>(UDA_TYPE_LONG, hi, true, UDA_TYPE_LONG);
            require_constant_wire_form<long>(UDA_TYPE_LONG, lo - 1, false, UDA_TYPE_LONG64);
            require_constant_wire_form<long>(UDA_TYPE_LONG, hi + 1, false, UDA_TYPE_LONG64);
            require_constant_wire_form<long>(UDA_TYPE_LONG, -(1L << 33), false, UDA_TYPE_LONG64);
            require_constant_wire_form<long>(UDA_TYPE_LONG, 1L << 33, false, UDA_TYPE_LONG64);
            require_constant_wire_form<unsigned long>(UDA_TYPE_UNSIGNED_LONG, 0, true, UDA_TYPE_UNSIGNED_LONG);
            require_constant_wire_form<unsigned long>(UDA_TYPE_UNSIGNED_LONG, UINT32_MAX, true, UDA_TYPE_UNSIGNED_LONG);
            require_constant_wire_form<unsigned long>(UDA_TYPE_UNSIGNED_LONG, 1UL << 32, false,
                                                      UDA_TYPE_UNSIGNED_LONG64);
            require_constant_wire_form<unsigned long>(UDA_TYPE_UNSIGNED_LONG, 1UL << 33, false,
                                                      UDA_TYPE_UNSIGNED_LONG64);
        }
    }
    SECTION("a 64-bit constant is a model for a current client whatever its value below 2^53") {
        const std::vector<int64_t> v(5, INT64_C(1) << 33);
        require_lossless_round_trip(UDA_TYPE_LONG64, v);
    }
}

namespace {

// A constant floating point dimension has no step to send; whether it travels as a model (with the smallest step the
// search reaches) or as an array, every peer must end up with the values it started with.
template <typename T>
void require_constant_float_exact(int type, T value)
{
    const std::vector<T> v(6, value);
    for (int protocol : {10, 11}) {
        Dim dim(type, v);
        if (compressDimForProtocol(&dim.d, protocol) == 0) {
            if (protocol < 11) {
                REQUIRE(legacy_decode<T>(dim.d) == v);
            }
            dim.drop_array();
            REQUIRE(uncompressDim(&dim.d) == 0);
        }
        REQUIRE(bitwise_equal(dim.values<T>(), v));
    }
}

} // namespace

TEST_CASE("Constant floating point dimensions reach every peer unchanged", "[compressDim][legacy]")
{
    require_constant_float_exact<float>(UDA_TYPE_FLOAT, -2.5f);
    require_constant_float_exact<double>(UDA_TYPE_DOUBLE, -2.5);
    require_constant_float_exact<double>(UDA_TYPE_DOUBLE, 0.0);
}

TEST_CASE("Whatever releases before 2.10 sent as a model, a client of those releases still receives intact",
          "[compressDim][legacy]")
{
    auto run = [](auto tag, int type) {
        using T = decltype(tag);
        CAPTURE(type);
        CHECK(compare_with_old_release<T>(type) > 0);
    };
    run(static_cast<signed char>(0), UDA_TYPE_CHAR);
    run(short{}, UDA_TYPE_SHORT);
    run(int{}, UDA_TYPE_INT);
    run(long{}, UDA_TYPE_LONG);
    run(static_cast<int64_t>(0), UDA_TYPE_LONG64);
    run(static_cast<unsigned short>(0), UDA_TYPE_UNSIGNED_SHORT);
    run(0u, UDA_TYPE_UNSIGNED_INT);
    run(0ul, UDA_TYPE_UNSIGNED_LONG);
    run(static_cast<uint64_t>(0), UDA_TYPE_UNSIGNED_LONG64);
    run(static_cast<unsigned char>(0), UDA_TYPE_UNSIGNED_CHAR);
    run(0.0f, UDA_TYPE_FLOAT);
    run(0.0, UDA_TYPE_DOUBLE);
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

    SECTION("default: plugin model validated, regular array compressed for the send only") {
        REQUIRE(prepareDimsForClient(data_block) == 0);
        {
            DimSendScope scope(data_block, 11);
            REQUIRE(scope.error() == 0);
            REQUIRE(dims[0].compressed == 1);
            REQUIRE(dims[1].compressed == 1);
        }
        REQUIRE(dims[0].compressed == 0);       // the caller's block is as it was
        REQUIRE(dims[1].compressed == 1);
    }
    SECTION("compressDim = 0: plain arrays on the wire, the plugin's model left in place") {
        data_block->client_block.compressDim = 0;
        REQUIRE(prepareDimsForClient(data_block) == 0);
        {
            DimSendScope scope(data_block, 11);
            REQUIRE(scope.error() == 0);
            REQUIRE(dims[0].compressed == 0);
            REQUIRE(dims[1].compressed == 0);
            REQUIRE(dims[1].dim != nullptr);
            const int* idx = reinterpret_cast<const int*>(dims[1].dim);
            REQUIRE(std::vector<int>(idx, idx + 4) == std::vector<int>{0, 1, 2, 3});
        }
        REQUIRE(dims[1].compressed == 1);
        REQUIRE(dims[1].dim == nullptr);
        REQUIRE(dims[1].diff == 1.0);
    }
    SECTION("invalid plugin model is reported before sending, whatever the client asked for") {
        dims[1].method = 2;          // explicit values, but no offs array
        dims[1].udoms = 4;
        data_block->data_n = 4;
        REQUIRE(prepareDimsForClient(data_block) == UNCOMPRESS_INVALID_MODEL);
        REQUIRE(dims[1].compressed == 1);    // left untouched on failure
        REQUIRE(data_block->data_n == 0);    // sent as an empty block, so no header is followed by a failed dimension
        data_block->data_n = 4;
        data_block->client_block.compressDim = 0;
        REQUIRE(prepareDimsForClient(data_block) == UNCOMPRESS_INVALID_MODEL);
        REQUIRE(data_block->data_n == 0);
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
        // UDA_TYPE_CHAR is signed 8-bit to the codec whatever the platform's plain char: 130 is out of range everywhere
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("a model through the whole signed char range is valid, one past it is not") {
        dim.d.data_type = UDA_TYPE_CHAR;
        dim.d.dim_n = 3;
        dim.d.method = UDA_DIM_METHOD_LINEAR;
        dim.d.dim0 = -128.0;
        dim.d.diff = 127.5;
        REQUIRE(uncompressDim(&dim.d) == 0);       // -128, -1 (-0.5 rounds away from zero), 127
        dim.d.dim0 = -129.0;
        REQUIRE(uncompressDim(&dim.d) == UNCOMPRESS_INVALID_MODEL);
    }
    SECTION("char dimensions are not compressed for legacy peers, whose char may be unsigned") {
        std::vector<signed char> v = {1, 2, 3, 4, 5};
        Dim d(UDA_TYPE_CHAR, v);
        REQUIRE(compressDimForProtocol(&d.d, 10) == 1);
        REQUIRE(d.d.compressed == 0);
        REQUIRE(compressDimForProtocol(&d.d, 11) == 0);
        REQUIRE(d.d.compressed == 1);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// What a peer older than protocol 11 is sent

namespace {

// Verbatim from the 2.9.3 client: methods 0-3 only.
template <typename T>
void decompress_2_9_3(const DIMS& ddim, T* dim_data)
{
    int ndata = ddim.dim_n;
    T d0 = (T)ddim.dim0;
    T diff = (T)ddim.diff;
    switch (ddim.method) {
        case 0:
            dim_data[0] = d0;
            for (int i = 1; i < ndata; i++) {
                dim_data[i] = dim_data[i - 1] + diff;
            }
            break;
        case 1: {
            int count = 0;
            for (unsigned int i = 0; i < ddim.udoms; i++) {
                for (int j = 0; j < *(ddim.sams + i); j++) {
                    dim_data[count++] = *((T*)ddim.offs + i) + (T)j * *((T*)ddim.ints + i);
                }
            }
            break;
        }
        case 2:
            for (unsigned int i = 0; i < ddim.udoms; i++) {
                dim_data[i] = *((T*)ddim.offs + i);
            }
            break;
        case 3:
            for (unsigned int i = 0; i < ddim.udoms; i++) {
                dim_data[i] = *((T*)ddim.offs) + (T)i * *((T*)ddim.ints);
            }
            break;
    }
}

// The values a 2.9.3 client ends up with for the dimension as sent.
template <typename T>
std::vector<T> received_by_2_9_3(const DIMS& sent)
{
    std::vector<T> out(sent.dim_n);
    if (sent.compressed == 0) {
        std::memcpy(out.data(), sent.dim, out.size() * sizeof(T));
    } else {
        REQUIRE(sent.method >= 0);
        REQUIRE(sent.method <= 3);      // a method this client does not have is a bug
        decompress_2_9_3<T>(sent, out.data());
    }
    return out;
}

// A one dimensional data block that owns nothing: the dimension is borrowed from a Dim.
struct Block {
    DATA_BLOCK db{};
    explicit Block(DIMS* dim, int compress = COMPRESS_DIM)
    {
        db.rank = 1;
        db.dims = dim;
        db.client_block.compressDim = compress;
    }
};

// A dimension as the forwarding path holds it: received compressed and uncompressed in place, so it has both
// the array and the model.
template <typename T>
void make_forwarded(Dim& dim, int method, double dim0, double diff)
{
    dim.d.compressed = 1;
    dim.d.method = method;
    dim.d.dim0 = dim0;
    dim.d.diff = diff;
    REQUIRE(uncompressDim(&dim.d) == 0);
}

} // anon namespace

TEST_CASE("A method 4 dimension is never sent to a peer that did not negotiate it", "[compressDim][legacy]")
{
    const double t0 = -0.1;
    const double dt = 1e-6;
    const int n = 5000;
    const auto original = fused_producer(t0, dt, n);

    // sanity: this data is one the model reproduces only when fused
    {
        Dim probe(UDA_TYPE_DOUBLE, original);
        REQUIRE(compressDim(&probe.d) == 0);
        REQUIRE(probe.d.method == UDA_DIM_METHOD_LINEAR_FMA);
    }

    Dim dim(UDA_TYPE_DOUBLE, std::vector<double>(n));
    make_forwarded<double>(dim, UDA_DIM_METHOD_LINEAR_FMA, t0, dt);
    REQUIRE(bitwise_equal(dim.values<double>(), original));
    Block block(&dim.d);

    for (int protocol : {10, 9, 8, 7}) {
        DYNAMIC_SECTION("protocol " << protocol) {
            {
                DimSendScope scope(&block.db, protocol);
                REQUIRE(scope.error() == 0);
                REQUIRE(dim.d.method != UDA_DIM_METHOD_LINEAR_FMA);
                REQUIRE(bitwise_equal(received_by_2_9_3<double>(dim.d), original));
            }
            // and the caller's dimension is as it was
            REQUIRE(dim.d.compressed == 1);
            REQUIRE(dim.d.method == UDA_DIM_METHOD_LINEAR_FMA);
            REQUIRE(bitwise_equal(dim.values<double>(), original));
        }
    }

    SECTION("a protocol 11 peer gets method 4 as it is") {
        DimSendScope scope(&block.db, 11);
        REQUIRE(dim.d.compressed == 1);
        REQUIRE(dim.d.method == UDA_DIM_METHOD_LINEAR_FMA);
    }
    SECTION("compression not wanted: a plain array whatever the protocol") {
        block.db.client_block.compressDim = 0;
        for (int protocol : {10, 11}) {
            DimSendScope scope(&block.db, protocol);
            REQUIRE(dim.d.compressed == 0);
            REQUIRE(bitwise_equal(dim.values<double>(), original));
        }
        REQUIRE(dim.d.compressed == 1);
    }
}

// A time base built by repeated addition (t[i] = t[i-1] + dt) is exactly what the cumulative decoder of a client older than
// protocol 11 reproduces; this release decodes method 0 as origin + i*step, which can differ in the last bit. A dimension
// compressed for a legacy peer is also expanded by this release (the server cache stores at an older protocol and reads it
// back with uncompressDim), so the model must be exact under both decoders or not be a model at all.
template <typename T>
std::vector<T> cumulative_producer(T t0, T dt, int n)
{
    std::vector<T> v(n);
    v[0] = t0;
    for (int i = 1; i < n; ++i) {
        volatile T sum = v[i - 1] + dt;
        v[i] = sum;
    }
    return v;
}

template <typename T>
void require_legacy_compression_lossless(int type, T t0, T dt, int n, int protocol, int& compressed_count)
{
    const auto original = cumulative_producer<T>(t0, dt, n);
    Dim dim(type, original);
    if (compressDimForProtocol(&dim.d, protocol) != 0) {
        return;
    }
    ++compressed_count;
    INFO("n=" << n << " t0=" << t0 << " dt=" << dt);
    REQUIRE(dim.d.method == UDA_DIM_METHOD_LINEAR);
    REQUIRE(bitwise_equal(legacy_decode<T>(dim.d), original));    // what a 2.9.3 client makes of it
    dim.drop_array();
    REQUIRE(uncompressDim(&dim.d) == 0);                          // what this release makes of it
    REQUIRE(bitwise_equal(dim.values<T>(), original));
}

TEST_CASE("A dimension compressed for a legacy peer is exact under this release's decoder too", "[compressDim][legacy]")
{
    for (int protocol : {8, 10}) {
        int compressed = 0;
        SECTION("float time bases built by repeated addition, protocol " + std::to_string(protocol)) {
            for (float dt : {0.0100002f, 0.0240059979f / 6.0f, 1e-3f, 0.1f, 1.0f / 3.0f, 7.5e-4f, 0.5f, 0.25f}) {
                for (float t0 : {0.0f, 0.1f, -0.25f, 0.114001207f}) {
                    for (int n = 3; n <= 200; ++n) {
                        require_legacy_compression_lossless<float>(UDA_TYPE_FLOAT, t0, dt, n, protocol, compressed);
                    }
                }
            }
            CHECK(compressed > 0);      // exactly representable steps are still compressed: the check is not vacuous
        }
        SECTION("double time bases built by repeated addition, protocol " + std::to_string(protocol)) {
            for (double dt : {1e-6, 0.1, 1.0 / 3.0, 2.5e-4, 0.0100002, 0.5, 0.125}) {
                for (double t0 : {0.0, -0.1, 0.5}) {
                    for (int n = 3; n <= 200; ++n) {
                        require_legacy_compression_lossless<double>(UDA_TYPE_DOUBLE, t0, dt, n, protocol, compressed);
                    }
                }
            }
            CHECK(compressed > 0);
        }
        SECTION("descending and long series, protocol " + std::to_string(protocol)) {
            // t0=0.249f dt=-0.0043659f n=176 was compressed and decoded wrongly before the legacy check applied to both decoders
            require_legacy_compression_lossless<float>(UDA_TYPE_FLOAT, 0.249f, -0.0043659f, 176, protocol, compressed);
            for (float dt : {-0.0043659f, -0.0100002f, -1e-3f, -0.5f}) {
                for (float t0 : {0.249f, 0.0f, 1.0f}) {
                    for (int n = 3; n <= 400; ++n) {
                        require_legacy_compression_lossless<float>(UDA_TYPE_FLOAT, t0, dt, n, protocol, compressed);
                    }
                }
            }
            for (double dt : {-1e-6, -0.1, -2.5e-4}) {
                for (int n : {500, 2048, 10000, 100000}) {
                    require_legacy_compression_lossless<double>(UDA_TYPE_DOUBLE, 0.5, dt, n, protocol, compressed);
                }
            }
            for (float dt : {1e-3f, 0.0100002f, 0.5f}) {
                for (int n : {1000, 10000, 100000}) {
                    require_legacy_compression_lossless<float>(UDA_TYPE_FLOAT, 0.1f, dt, n, protocol, compressed);
                }
            }
            CHECK(compressed > 0);      // exactly representable steps are still compressed: not vacuous
        }
        SECTION("the probe series of the release review, protocol " + std::to_string(protocol)) {
            // float series whose element 2 (n=11), 6 (n=15, 17) the unfused decoder got wrong
            for (int n : {11, 15, 17}) {
                for (float dt : {0.0100002f, 0.0120030f, 0.0240059979f / 4.0f}) {
                    require_legacy_compression_lossless<float>(UDA_TYPE_FLOAT, 0.1f, dt, n, protocol, compressed);
                }
            }
        }
    }
}

// Decision (uda-8xg.68): a method 0 model decodes as origin + i*step in the dimension's type, whatever protocol it came at.
// It is not decoded by cumulative addition even where that is what a 2.9.3 client would show: for an axis 2.9.3
// compressed, origin + i*step is the more accurate (the cumulative sum drifts by tens of steps at n = 1e5 in float).
TEST_CASE("A method 0 model decodes as origin + i*step, not by cumulative addition", "[compressDim][legacy]")
{
    const int n = 100000;
    const float t0 = 0.0f;
    const float dt = 1e-6f;
    const auto original = unfused_producer<float>(t0, dt, n);

    Dim dim;
    dim.d.data_type = UDA_TYPE_FLOAT;
    dim.d.dim_n = n;
    dim.d.compressed = 1;
    dim.d.method = 0;
    dim.d.dim0 = t0;
    dim.d.diff = dt;
    REQUIRE(uncompressDim(&dim.d) == 0);
    REQUIRE(bitwise_equal(dim.values<float>(), original));

    const auto cumulative = cumulative_producer<float>(t0, dt, n);
    CHECK_FALSE(bitwise_equal(dim.values<float>(), cumulative));    // the two really differ here
}

TEST_CASE("A method 0 model is sent to an old peer only if its cumulative decoder reproduces it", "[compressDim][legacy]")
{
    const int n = 5000;
    const auto original = unfused_producer(-0.1, 1e-6, n);

    Dim dim(UDA_TYPE_DOUBLE, std::vector<double>(n));
    make_forwarded<double>(dim, UDA_DIM_METHOD_LINEAR, -0.1, 1e-6);
    REQUIRE(bitwise_equal(dim.values<double>(), original));
    Block block(&dim.d);

    // The cumulative sum of 5000 steps is not the same as t0 + i*dt, so this must have been expanded.
    {
        DimSendScope scope(&block.db, 10);
        REQUIRE(bitwise_equal(received_by_2_9_3<double>(dim.d), original));
        REQUIRE(dim.d.compressed == 0);
    }
    DimSendScope scope(&block.db, 11);
    REQUIRE(dim.d.compressed == 1);
}

TEST_CASE("A model a legacy decoder evaluates with undefined behaviour is expanded for it", "[compressDim][legacy]")
{
    SECTION("step outside the dimension's type") {
        Dim dim(UDA_TYPE_SHORT, std::vector<short>(2));
        make_forwarded<short>(dim, UDA_DIM_METHOD_LINEAR, -30000.0, 60000.0);
        REQUIRE(dim.values<short>() == (std::vector<short>{-30000, 30000}));
        Block block(&dim.d);
        DimSendScope scope(&block.db, 10);
        REQUIRE(dim.d.compressed == 0);
        REQUIRE(dim.values<short>() == (std::vector<short>{-30000, 30000}));
    }
    SECTION("values at the limits of int are compressed for legacy peers without overflow") {
        const std::vector<int> v = {INT_MAX - 4, INT_MAX - 2, INT_MAX};
        Dim dim(UDA_TYPE_INT, v);
        REQUIRE(compressDimForProtocol(&dim.d, 10) == 0);
        REQUIRE(received_by_2_9_3<int>(dim.d) == v);
    }
    SECTION("a descending sequence ending at the bottom of int") {
        const std::vector<int> v = {INT_MIN + 4, INT_MIN + 2, INT_MIN};
        Dim dim(UDA_TYPE_INT, v);
        REQUIRE(compressDimForProtocol(&dim.d, 10) == 0);
        REQUIRE(received_by_2_9_3<int>(dim.d) == v);
    }
    SECTION("a step the legacy decoder would have to overflow to apply is not compressed") {
        const std::vector<int> v = {INT_MIN, 0, INT_MAX};     // irregular by one
        require_not_compressed(UDA_TYPE_INT, v, 10);
    }
    SECTION("short values spanning most of the type") {
        const std::vector<short> v = {-30000, -10000, 10000, 30000};
        Dim dim(UDA_TYPE_SHORT, v);
        REQUIRE(compressDimForProtocol(&dim.d, 10) == 0);
        REQUIRE(received_by_2_9_3<short>(dim.d) == v);
    }
}

TEST_CASE("A forwarded compressed CHAR dimension is expanded for a legacy peer and restored", "[compressDim][legacy]")
{
    // Plain char may be unsigned in a legacy client, so no model of this type may be sent to one.
    Dim dim(UDA_TYPE_CHAR, std::vector<signed char>(5));
    dim.d.compressed = 1;
    dim.d.method = UDA_DIM_METHOD_LINEAR;
    dim.d.dim0 = 10.0;
    dim.d.diff = 2.0;
    REQUIRE(uncompressDim(&dim.d) == 0);        // as a forwarded dimension holds it: the array and the model
    Block block(&dim.d);
    {
        DimSendScope scope(&block.db, 10);
        REQUIRE(scope.error() == 0);
        REQUIRE(dim.d.compressed == 0);
        REQUIRE(dim.values<signed char>() == (std::vector<signed char>{10, 12, 14, 16, 18}));
    }
    REQUIRE(dim.d.compressed == 1);
    REQUIRE(dim.d.method == UDA_DIM_METHOD_LINEAR);
    REQUIRE(dim.d.dim0 == 10.0);
    REQUIRE(dim.d.diff == 2.0);
    {
        DimSendScope scope(&block.db, 11);
        REQUIRE(dim.d.compressed == 1);
    }
}

TEST_CASE("Sending leaves the server's data block untouched", "[compressDim]")
{
    const auto original = unfused_producer(0.0, 0.25, 1000);

    Dim dim(UDA_TYPE_DOUBLE, original);
    Block block(&dim.d);
    const DIMS before = dim.d;

    SECTION("a legacy send (e.g. the cache write) does not leave a legacy model for the next client") {
        {
            DimSendScope cache(&block.db, 8);
            REQUIRE(dim.d.compressed == 1);
        }
        REQUIRE(std::memcmp(&before, &dim.d, sizeof(DIMS)) == 0);
        DimSendScope client(&block.db, 11);
        REQUIRE(dim.d.compressed == 1);
        REQUIRE(dim.d.method == UDA_DIM_METHOD_LINEAR);
    }
    SECTION("noDimCompression does not overwrite the plugin's model") {
        Dim model(UDA_TYPE_DOUBLE, std::vector<double>(1));
        model.drop_array();
        model.d.dim_n = 1000;
        model.d.compressed = 1;
        model.d.method = UDA_DIM_METHOD_LINEAR;
        model.d.dim0 = 0.0;
        model.d.diff = 0.25;
        Block plugin(&model.d, 0);
        {
            DimSendScope scope(&plugin.db, 11);
            REQUIRE(model.d.compressed == 0);
            REQUIRE(bitwise_equal(model.values<double>(), original));
        }
        REQUIRE(model.d.compressed == 1);
        REQUIRE(model.d.dim == nullptr);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Golden vectors: element i of a linear model, as bit patterns computed offline with exact arithmetic

namespace {

struct FloatVector { uint32_t dim0, diff; int i; uint32_t fma, unfused; };
struct DoubleVector { uint64_t dim0, diff; int i; uint64_t fma, unfused; };

// Generated by test/compress_dims/gen_golden_vectors.py (exact rational arithmetic, seed 20260521).
// {type, dim0 bits, diff bits, i, fma bits, unfused bits}
static const FloatVector FLOAT_VECTORS[] = {
    {0x21800000u, 0x39800800u, 4097, 0x3F801001u, 0x3F801000u},  // double rounding
    {0x36906427u, 0x38716644u, 2081, 0x3DF54C4Bu, 0x3DF54C4Cu},
    {0x389ACAB8u, 0x3ABD3E87u, 1452, 0x40062D0Au, 0x40062D0Bu},
    {0x3C3604F4u, 0x3AD92D47u, 2684, 0x408EAA6Eu, 0x408EAA6Du},
    {0x340491E9u, 0x38556149u, 2867, 0x3E155B11u, 0x3E155B10u},
    {0xB88F4D2Au, 0x32C8FEE2u, 2575, 0xB7078B6Eu, 0xB7078B70u},
    {0x30EC1F63u, 0x38B02D11u, 2063, 0x3E317766u, 0x3E317765u},
    {0x3C0C8700u, 0xBB1EC496u, 1732, 0xC085FEFDu, 0xC085FEFEu},
    {0xBB5E6B39u, 0x3C01250Bu, 2898, 0x41B6B7B7u, 0x41B6B7B8u},
    {0x31C27AF0u, 0x31EF0F2Eu, 270, 0x35FCE47Du, 0x35FCE47Eu},
    {0x3608D5C5u, 0x38A129D1u, 2927, 0x3E66562Cu, 0x3E66562Du},
    {0xB7A81543u, 0x39D233D5u, 402, 0x3E250572u, 0x3E250571u},
    {0x33802B2Fu, 0xB5542C5Au, 768, 0xBA1F1D42u, 0xBA1F1D43u},
    {0x390D4C3Fu, 0x3A05EC70u, 606, 0x3E9E9482u, 0x3E9E9483u},
};
static const DoubleVector DOUBLE_VECTORS[] = {
    {0x3E7405DA3301B49Cull, 0xBEC7777E84AC919Eull, 1248, 0xBF6C997A25FDEB75ull, 0xBF6C997A25FDEB76ull},
    {0xBF1A60435DD12E7Eull, 0x3F41CB6002BF6A94ull, 908, 0x3FDF8D0640A999F0ull, 0x3FDF8D0640A999EFull},
    {0x3EFD0C932A567297ull, 0x3ED11C4AB5CAA672ull, 1246, 0x3F74EEF97B5E6BFAull, 0x3F74EEF97B5E6BFBull},
    {0x3EEA0AC55656A82Full, 0xBEEA914F52A41BDCull, 143, 0xBF5D7A4113A6A9CFull, 0xBF5D7A4113A6A9D0ull},
    {0x3F4ECB1F70C41C68ull, 0x3F15762F30264206ull, 2983, 0x3FCF614F1AB27D87ull, 0x3FCF614F1AB27D86ull},
    {0x3F640EE05D1A2392ull, 0x3F8B0381EF5A23ACull, 169, 0x4001DA547F19C815ull, 0x4001DA547F19C816ull},
    {0xBF732ACD0DCA70A5ull, 0x3F5D90CC6E564724ull, 123, 0x3FCBCFCE099894D7ull, 0x3FCBCFCE099894D8ull},
    {0x3EBD7D7969090563ull, 0xBE4EB554E5D613EBull, 2469, 0xBF0196C1F18252B6ull, 0xBF0196C1F18252B7ull},
    {0x3EB4DE7E67035042ull, 0x3E4422E3302E4F80ull, 1005, 0x3EE65F0D45E9DD8Full, 0x3EE65F0D45E9DD8Eull},
    {0x3E1E373AEC0CE628ull, 0x3F72EC657CD40721ull, 1375, 0x401968ED467BEBCDull, 0x401968ED467BEBCEull},
    {0x3ECD0605D75CE422ull, 0x3E443B6888657524ull, 618, 0x3EE3775C0C28743Bull, 0x3EE3775C0C28743Aull},
    {0x3F1D0043302A2E02ull, 0xBE43E4E74041E54Bull, 1938, 0x3F184B6C3B069733ull, 0x3F184B6C3B069734ull},
    {0x3EA226811A30C6FEull, 0x3F5BA600AB647201ull, 2934, 0x4013CE08DF12155Eull, 0x4013CE08DF12155Dull},
    {0x3EBDEBC004476966ull, 0x3E69BCE40CB1715Eull, 1754, 0x3F1682B54FF015FDull, 0x3F1682B54FF015FEull},
};

template <typename T, typename U>
T from_bit_pattern(U pattern)
{
    static_assert(sizeof(T) == sizeof(U), "pattern width");
    T value;
    std::memcpy(&value, &pattern, sizeof(T));
    return value;
}

// Decode element `index` of a linear model of the given method through the public decoder.
template <typename T>
T decode_element(int type, int method, double dim0, double diff, int index)
{
    Dim dim(type, std::vector<T>(1));
    dim.drop_array();
    dim.d.dim_n = index + 1;
    dim.d.compressed = 1;
    dim.d.method = method;
    dim.d.dim0 = dim0;
    dim.d.diff = diff;
    REQUIRE(uncompressDim(&dim.d) == 0);
    return dim.values<T>()[index];
}

template <typename T, typename Vector, typename U>
void check_golden(int type, const Vector& v, U fma_bits, U unfused_bits)
{
    const double dim0 = static_cast<double>(from_bit_pattern<T>(v.dim0));
    const double diff = static_cast<double>(from_bit_pattern<T>(v.diff));
    const T fused = decode_element<T>(type, UDA_DIM_METHOD_LINEAR_FMA, dim0, diff, v.i);
    const T plain = decode_element<T>(type, UDA_DIM_METHOD_LINEAR, dim0, diff, v.i);
    U got_fused, got_plain;
    std::memcpy(&got_fused, &fused, sizeof(T));
    std::memcpy(&got_plain, &plain, sizeof(T));
    CHECK(got_fused == fma_bits);
    CHECK(got_plain == unfused_bits);
    CHECK(got_fused != got_plain);       // the vectors are ones where the two methods differ
}

} // anon namespace

TEST_CASE("Method 4 and method 0 match independently computed bit patterns", "[compressDim][golden]")
{
    SECTION("float") {
        for (const auto& v : FLOAT_VECTORS) {
            DYNAMIC_SECTION("float i=" << v.i << " dim0=0x" << std::hex << v.dim0) {
                check_golden<float>(UDA_TYPE_FLOAT, v, v.fma, v.unfused);
            }
        }
    }
    SECTION("double") {
        for (const auto& v : DOUBLE_VECTORS) {
            DYNAMIC_SECTION("double i=" << v.i << " dim0=0x" << std::hex << v.dim0) {
                check_golden<double>(UDA_TYPE_DOUBLE, v, v.fma, v.unfused);
            }
        }
    }
}

// Documented in docs/plugins/arguments-and-data.md: a plugin's model of a 64-bit integer dimension is evaluated in double,
// so it is exact only while everything in it stays within 2^53. This pins the loss; it does not say it is wanted.
TEST_CASE("A supplied model of a 64-bit integer dimension is rounded to double beyond 2^53", "[compressDim][int64]")
{
    constexpr int64_t LIMIT = INT64_C(1) << 53;

    auto linear = [](int type, int method, double origin, double step, int n) {
        Dim dim;
        dim.d.data_type = type;
        dim.d.compressed = 1;
        dim.d.method = method;
        dim.d.dim_n = n;
        dim.d.dim0 = origin;
        dim.d.diff = step;
        REQUIRE(uncompressDim(&dim.d) == 0);
        return dim.values<int64_t>();
    };
    // One domain, whose start is a 64-bit integer in the model itself
    auto domain = [](int method, int64_t origin, int64_t step, int n) {
        Dim dim;
        dim.d.data_type = UDA_TYPE_LONG64;
        dim.d.compressed = 1;
        dim.d.method = method;
        dim.d.dim_n = n;
        dim.d.udoms = method == 1 ? 1 : n;
        dim.d.sams = static_cast<int*>(calloc(n, sizeof(int)));
        dim.d.offs = static_cast<char*>(calloc(n, sizeof(int64_t)));
        dim.d.ints = static_cast<char*>(calloc(n, sizeof(int64_t)));
        dim.d.sams[0] = n;
        for (int i = 0; i < n; ++i) {
            const int64_t off = method == 2 ? origin + i * step : origin;
            std::memcpy(dim.d.offs + i * sizeof(int64_t), &off, sizeof(off));
            std::memcpy(dim.d.ints + i * sizeof(int64_t), &step, sizeof(step));
        }
        REQUIRE(uncompressDim(&dim.d) == 0);
        return dim.values<int64_t>();
    };
    using V = std::vector<int64_t>;
    const V rounded = {LIMIT, LIMIT, LIMIT + 2, LIMIT + 4};     // for LIMIT + 0, 1, 2, 3

    SECTION("exact up to the limit") {
        const V expected = {LIMIT - 3, LIMIT - 2, LIMIT - 1, LIMIT};
        for (const int method : {0, 4}) {
            REQUIRE(linear(UDA_TYPE_LONG64, method, LIMIT - 3, 1, 4) == expected);
            REQUIRE(linear(UDA_TYPE_UNSIGNED_LONG64, method, LIMIT - 3, 1, 4) == expected);
            REQUIRE(linear(UDA_TYPE_LONG64, method, -LIMIT, 1, 3) == V{-LIMIT, -LIMIT + 1, -LIMIT + 2});
        }
        REQUIRE(domain(1, LIMIT - 3, 1, 4) == expected);
        REQUIRE(domain(3, LIMIT - 3, 1, 4) == expected);
    }
    SECTION("rounded beyond it, without an error") {
        for (const int method : {0, 4}) {
            REQUIRE(linear(UDA_TYPE_LONG64, method, LIMIT, 1, 4) == rounded);
            REQUIRE(linear(UDA_TYPE_UNSIGNED_LONG64, method, LIMIT, 1, 4) == rounded);
        }
        REQUIRE(domain(1, LIMIT, 1, 4) == rounded);
        REQUIRE(domain(3, LIMIT, 1, 4) == rounded);
        REQUIRE(domain(3, LIMIT + 1, 1, 1) == V{LIMIT});        // the start alone
        REQUIRE(linear(UDA_TYPE_LONG64, 0, 1.8e18, 1, 129).back() == INT64_C(1800000000000000000));    // spacing 256
        REQUIRE(linear(UDA_TYPE_LONG64, 0, 1.8e18, 1, 130).back() == INT64_C(1800000000000000256));
    }
    SECTION("native long is the same where it is 64 bits") {
        if constexpr (sizeof(long) == 8) {
            REQUIRE(linear(UDA_TYPE_LONG, 0, LIMIT, 1, 4) == rounded);
            REQUIRE(linear(UDA_TYPE_UNSIGNED_LONG, 0, LIMIT, 1, 4) == rounded);
        }
    }
    SECTION("method 0 also rounds the product, method 4 does not") {
        const double step = 3002399751580331.0;                 // 3 * step is 2^53 + 1
        REQUIRE(linear(UDA_TYPE_LONG64, 0, -LIMIT, step, 4).back() == 0);
        REQUIRE(linear(UDA_TYPE_LONG64, 4, -LIMIT, step, 4).back() == 1);
    }
    SECTION("explicit values and arrays are exact") {
        const V exact = {LIMIT, LIMIT + 1, LIMIT + 2, LIMIT + 3};
        REQUIRE(domain(2, LIMIT, 1, 4) == exact);
        require_not_compressed<int64_t>(UDA_TYPE_LONG64, exact);
    }
    SECTION("switching compression off does not avoid it: the server expands the model the same way") {
        Dim dim;
        dim.d.data_type = UDA_TYPE_LONG64;
        dim.d.compressed = 1;
        dim.d.dim_n = 4;
        dim.d.dim0 = static_cast<double>(LIMIT);
        dim.d.diff = 1;
        DATA_BLOCK block = {};
        block.rank = 1;
        block.dims = &dim.d;
        block.client_block.compressDim = 0;
        DimSendScope scope(&block, UDA_PROTOCOL_2_10);
        REQUIRE(scope.error() == 0);
        REQUIRE(dim.d.compressed == 0);
        REQUIRE(dim.values<int64_t>() == rounded);
    }
}

TEST_CASE("The compressor reproduces golden vectors as method 4 and the receiver decodes them exactly", "[compressDim][golden]")
{
    // Build the array the way a producer using fma would, from the golden operands, and require method 4 on the way out.
    for (const auto& v : FLOAT_VECTORS) {
        const float dim0 = from_bit_pattern<float>(v.dim0);
        const float diff = from_bit_pattern<float>(v.diff);
        const auto data = fused_producer(dim0, diff, v.i + 1);
        Dim dim(UDA_TYPE_FLOAT, data);
        REQUIRE(compressDim(&dim.d) == 0);
        REQUIRE(dim.d.method == UDA_DIM_METHOD_LINEAR_FMA);
        REQUIRE(from_bit_pattern<uint32_t>(data.back()) == v.fma);
        dim.drop_array();
        REQUIRE(uncompressDim(&dim.d) == 0);
        REQUIRE(bitwise_equal(dim.values<float>(), data));
    }
    for (const auto& v : DOUBLE_VECTORS) {
        const double dim0 = from_bit_pattern<double>(v.dim0);
        const double diff = from_bit_pattern<double>(v.diff);
        const auto data = fused_producer(dim0, diff, v.i + 1);
        Dim dim(UDA_TYPE_DOUBLE, data);
        REQUIRE(compressDim(&dim.d) == 0);
        REQUIRE(dim.d.method == UDA_DIM_METHOD_LINEAR_FMA);
        REQUIRE(from_bit_pattern<uint64_t>(data.back()) == v.fma);
        dim.drop_array();
        REQUIRE(uncompressDim(&dim.d) == 0);
        REQUIRE(bitwise_equal(dim.values<double>(), data));
    }
}
