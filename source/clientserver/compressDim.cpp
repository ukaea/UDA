#include "compressDimInternal.h"

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

#include <clientserver/udaTypes.h>
#include <clientserver/udaDefines.h>

#include "nativeLong.h"
#include "udaErrors.h"

// The models are defined in IEEE-754 arithmetic in the dimension's own type. An extended precision evaluation method
// (x87, FLT_EVAL_METHOD 2) would round differently, and so would a fused or reassociated build (see
// uda_pin_floating_point in cmake/UDAStrictFloat.cmake).
static_assert(FLT_EVAL_METHOD == 0, "dimension compression requires evaluation in the operands' own precision");
static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559,
              "dimension compression requires IEEE-754 float and double");

namespace {

// Largest integer magnitude that survives a round trip through the double-typed dim0/diff wire fields.
constexpr double MAX_EXACT_INT = 9007199254740992.0; // 2^53

// Shortest dimension worth compressing.
constexpr int MIN_COMPRESS_LENGTH = 3;

// How far either side of the mean step to search, in ulps, for a step that reproduces the data exactly.
// The producer's step and the mean (last - first) / (n - 1) usually differ by an ulp or two.
constexpr int STEP_SEARCH_ULPS = 4;

// Precision the linear models are evaluated in: the dimension's own type for floating point data
// (so float time bases built in float arithmetic are reproduced), double for integer data.
template <typename T>
using eval_t = std::conditional_t<std::is_floating_point_v<T>, T, double>;

// Round the product to the evaluation type before the addition. The volatile store stops the compiler
// contracting a*b+c into a fused multiply-add (clang does this by default, gcc where the target has FMA),
// so this evaluates identically on every platform and matches producers that compute t0 + i*dt.
// The volatile is defence in depth: the build also pins -ffp-contract=off and -fno-fast-math for this file
// (cmake/UDAStrictFloat.cmake), but this function must stay correct if it is compiled without them.
template <typename E>
E linear_unfused(E origin, E step, E index)
{
    volatile E product = index * step;
    return origin + product;
}

// Explicitly fused, correctly rounded on every platform: matches producers that used fma, and is the most
// accurate evaluation of a model with no original data to match (multi-domain methods 1 and 3).
template <typename E>
E linear_fused(E origin, E step, E index)
{
    return std::fma(index, step, origin);
}

// Exclusive upper bound and inclusive lower bound of an integer type, as doubles (exact powers of two).
template <typename T>
double int_upper_exclusive()
{
    return std::ldexp(1.0, std::numeric_limits<T>::digits);
}

template <typename T>
double int_lower()
{
    return static_cast<double>(std::numeric_limits<T>::lowest());
}

template <typename T, typename E>
T to_type(E value)
{
    if constexpr (std::is_integral_v<T>) {
        // Clamp so the conversion is always defined; validate_model rejects models that leave the type's range.
        const double rounded = std::round(static_cast<double>(value));
        if (!(rounded >= int_lower<T>())) {
            return std::numeric_limits<T>::lowest();
        }
        if (rounded >= int_upper_exclusive<T>()) {
            return std::numeric_limits<T>::max();
        }
        return static_cast<T>(rounded);
    } else {
        return static_cast<T>(value);
    }
}

// Can a model value be converted to T without leaving T's range?
template <typename T>
bool representable(double value)
{
    if (!std::isfinite(value)) {
        return false;
    }
    if constexpr (std::is_integral_v<T>) {
        const double rounded = std::round(value);
        return rounded >= int_lower<T>() && rounded < int_upper_exclusive<T>();
    } else {
        return std::fabs(value) <= static_cast<double>(std::numeric_limits<T>::max());
    }
}

// Is every value of a linear model of count elements representable in T, by the rule receivers apply before they expand
// it? (Linear models reach their extremes at the end points.) The end point is evaluated in double whatever T is.
template <typename T>
bool linear_in_range(double origin, double step, int count)
{
    // The step need not be a value of T (e.g. a negative step for an unsigned type), but it must be finite,
    // and within range of the floating point type it is converted to for evaluation.
    const bool step_ok = std::is_integral_v<T> ? std::isfinite(step) : representable<T>(step);
    if (!representable<T>(origin) || !step_ok) {
        return false;
    }
    return count <= 0 || representable<T>(origin + static_cast<double>(count - 1) * step);
}

template <typename T>
T evaluate(int method, double dim0, double diff, int i)
{
    using E = eval_t<T>;
    const auto origin = static_cast<E>(dim0);
    const auto step = static_cast<E>(diff);
    const auto index = static_cast<E>(i);
    return method == UDA_DIM_METHOD_LINEAR_FMA
           ? to_type<T>(linear_fused(origin, step, index))
           : to_type<T>(linear_unfused(origin, step, index));
}

// Bitwise equality, so that compression is lossless for signed zeros as well as values.
template <typename T>
bool identical(T a, T b)
{
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

template <typename T>
bool model_exact(const T* x, int n, int method, double origin, double step)
{
    for (int i = 0; i < n; ++i) {
        if (!identical(evaluate<T>(method, origin, step, i), x[i])) {
            return false;
        }
    }
    return true;
}

// Can a double be converted to T the way a C cast does (truncating) without undefined behaviour?
template <typename T>
bool truncatable(double value)
{
    if (!std::isfinite(value)) {
        return false;
    }
    if constexpr (std::is_integral_v<T>) {
        const double truncated = std::trunc(value);
        return truncated >= int_lower<T>() && truncated < int_upper_exclusive<T>();
    } else {
        return std::fabs(value) <= static_cast<double>(std::numeric_limits<T>::max());
    }
}

// a + b in T, refusing results the legacy decoder would only produce through overflow (undefined for signed
// types, and not something to rely on for unsigned).
template <typename T>
bool checked_add(T a, T b, T& out)
{
    if constexpr (std::is_integral_v<T>) {
        constexpr T lo = std::numeric_limits<T>::lowest();
        constexpr T hi = std::numeric_limits<T>::max();
        if ((b > 0 && a > static_cast<T>(hi - b)) || (b < 0 && a < static_cast<T>(lo - b))) {
            return false;
        }
        out = static_cast<T>(a + b);
        return true;
    } else {
        volatile T sum = a + b;     // stored in T, whatever precision the compiler evaluates intermediates in
        out = sum;
        return std::isfinite(out);
    }
}

// Walk the values the decoder shipped in clients older than protocol 11 produces for method 0: cumulative
// addition in the native type of an origin and step truncated to that type. visit(i, value) returns false to stop.
// Returns false if the legacy decoder's behaviour is undefined for the model (conversion or addition out of range)
// or the visitor stopped, so that a true result means "the legacy decoder reproduces exactly what was visited".
template <typename T, typename Visit>
bool legacy_walk(double origin, double step, int n, Visit&& visit)
{
    if (n <= 0 || !truncatable<T>(origin) || !truncatable<T>(step)) {
        return false;
    }
    const T diff = static_cast<T>(step);
    T value = static_cast<T>(origin);
    if (!visit(0, value)) {
        return false;
    }
    for (int i = 1; i < n; ++i) {
        if (!checked_add(value, diff, value) || !visit(i, value)) {
            return false;
        }
    }
    return true;
}

template <typename T>
bool legacy_decoder_exact(const T* x, int n, double origin, double step)
{
    return legacy_walk<T>(origin, step, n, [x](int i, T value) { return identical(value, x[i]); });
}

// Candidate steps: the mean step, then neighbours outwards one ulp at a time (floating point only).
template <typename T>
std::vector<double> candidate_steps(const T* x, int n)
{
    if constexpr (std::is_integral_v<T>) {
        // Signed 64-bit difference: no unsigned wrap-around on descending sequences.
        return { static_cast<double>(static_cast<int64_t>(x[1]) - static_cast<int64_t>(x[0])) };
    } else {
        using E = eval_t<T>;
        const auto mean = static_cast<E>(
                (static_cast<double>(x[n - 1]) - static_cast<double>(x[0])) / static_cast<double>(n - 1));
        std::vector<double> steps = { static_cast<double>(mean) };
        E up = mean;
        E down = mean;
        for (int k = 0; k < STEP_SEARCH_ULPS; ++k) {
            up = std::nextafter(up, std::numeric_limits<E>::infinity());
            down = std::nextafter(down, -std::numeric_limits<E>::infinity());
            steps.push_back(static_cast<double>(up));
            steps.push_back(static_cast<double>(down));
        }
        return steps;
    }
}

// A constant native long (UDA_TYPE_LONG, UDA_TYPE_UNSIGNED_LONG) whose value does not fit the 32 bits those types
// travel as.
bool constant_beyond_native_long(int data_type, double value)
{
    if (data_type == UDA_TYPE_LONG) {
        return value < -2147483648.0 || value > 2147483647.0;
    }
    return data_type == UDA_TYPE_UNSIGNED_LONG && (value < 0.0 || value > 4294967295.0);
}

template <typename T>
int compress(DIMS* ddim, bool legacy_client)
{
    const T* x = reinterpret_cast<const T*>(ddim->dim);
    const int n = ddim->dim_n;

    if (n < MIN_COMPRESS_LENGTH) {
        return 1;
    }

    for (int i = 0; i < n; ++i) {
        if constexpr (std::is_integral_v<T>) {
            if (std::fabs(static_cast<double>(x[i])) > MAX_EXACT_INT) {
                return 1;
            }
        } else {
            if (!std::isfinite(x[i])) {
                return 1;
            }
        }
    }

    const auto origin = static_cast<double>(x[0]);

    // Lossless: compress only when the decoder the receiving client runs reproduces every element exactly.
    // Legacy clients only understand method 0, which they decode by cumulative addition.
    const int modern_methods[] = { UDA_DIM_METHOD_LINEAR, UDA_DIM_METHOD_LINEAR_FMA };
    const int n_methods = (legacy_client || std::is_integral_v<T>) ? 1 : 2;  // models coincide for integers

    for (double step : candidate_steps(x, n)) {
        // A constant dimension is a model with a zero step. Integer dimensions have always been sent that way
        // (releases before 2.10 compress them, and clients that old cannot rebuild a native long dimension with
        // negative values from the plain array). A constant floating point dimension is not a candidate here; it can
        // still go out as a model through the neighbouring steps below. A native long constant beyond 32 bits stays an
        // array, which is then sent as the 64-bit type: a client whose long is 4 bytes refuses such a model.
        if (step == 0.0) {
            if constexpr (!std::is_integral_v<T>) {
                continue;
            } else if (constant_beyond_native_long(ddim->data_type, origin)) {
                continue;
            }
        }
        // The receiver checks the end point in double before it expands anything. Near the limits of float and double
        // that can fail for a model whose own evaluation is exact, and the client would then refuse the dimension.
        if (!linear_in_range<T>(origin, step, n)) {
            continue;
        }
        for (int m = 0; m < n_methods; ++m) {
            const int method = modern_methods[m];
            // A model sent to a legacy peer is also expanded by this release: it is cached at an older protocol and read
            // back with uncompressDim, and a plugin or another server may forward it on. So it must be exact under both
            // decoders (cumulative addition there, origin + i*step here) or not be sent as a model at all.
            const bool exact = legacy_client
                               ? legacy_decoder_exact(x, n, origin, step) && model_exact(x, n, method, origin, step)
                               : model_exact(x, n, method, origin, step);
            if (exact) {
                ddim->compressed = 1;
                ddim->method = method;
                ddim->dim0 = origin;
                ddim->diff = step;
                return 0;
            }
        }
    }

    return 1;
}

// Check a compression model before any memory is written: these fields arrive off the wire or from plugins.
// The model must be consistent with the dimension length, and every value it produces must be representable
// in the dimension's type (linear models reach their extremes at the end points).
template <typename T>
int validate_model(const DIMS* ddim)
{
    const int n = ddim->dim_n;
    const T* offs = reinterpret_cast<const T*>(ddim->offs);
    const T* ints = reinterpret_cast<const T*>(ddim->ints);

    switch (ddim->method) {
        case UDA_DIM_METHOD_LINEAR:
        case UDA_DIM_METHOD_LINEAR_FMA:
            return linear_in_range<T>(ddim->dim0, ddim->diff, n) ? 0 : UNCOMPRESS_INVALID_MODEL;
        case 1: {
            if (ddim->udoms > 0 && (ddim->sams == nullptr || offs == nullptr || ints == nullptr)) {
                return UNCOMPRESS_INVALID_MODEL;
            }
            int64_t total = 0;
            for (unsigned int d = 0; d < ddim->udoms; ++d) {
                if (ddim->sams[d] < 0
                    || !linear_in_range<T>(static_cast<double>(offs[d]), static_cast<double>(ints[d]), ddim->sams[d])) {
                    return UNCOMPRESS_INVALID_MODEL;
                }
                total += ddim->sams[d];
            }
            return total == n ? 0 : UNCOMPRESS_INVALID_MODEL;
        }
        case 2:
            return (ddim->udoms == static_cast<unsigned int>(n) && offs != nullptr) ? 0 : UNCOMPRESS_INVALID_MODEL;
        case 3:
            if (ddim->udoms != static_cast<unsigned int>(n) || offs == nullptr || ints == nullptr) {
                return UNCOMPRESS_INVALID_MODEL;
            }
            return linear_in_range<T>(static_cast<double>(offs[0]), static_cast<double>(ints[0]), n)
                   ? 0 : UNCOMPRESS_INVALID_MODEL;
        default:
            return UNCOMPRESS_UNKNOWN_METHOD;
    }
}

// Evaluate a validated model into out[0 .. dim_n).
template <typename T>
void decode_into(const DIMS* ddim, T* out)
{
    const int n = ddim->dim_n;
    const T* offs = reinterpret_cast<const T*>(ddim->offs);
    const T* ints = reinterpret_cast<const T*>(ddim->ints);

    switch (ddim->method) {
        case UDA_DIM_METHOD_LINEAR:
        case UDA_DIM_METHOD_LINEAR_FMA:
            for (int i = 0; i < n; ++i) {
                out[i] = evaluate<T>(ddim->method, ddim->dim0, ddim->diff, i);
            }
            break;
        case 1: {
            int k = 0;
            for (unsigned int d = 0; d < ddim->udoms; ++d) {
                for (int j = 0; j < ddim->sams[d]; ++j) {
                    out[k++] = evaluate<T>(UDA_DIM_METHOD_LINEAR_FMA, offs[d], ints[d], j);
                }
            }
            break;
        }
        case 2:
            for (int i = 0; i < n; ++i) {
                out[i] = offs[i];
            }
            break;
        case 3:
            for (int i = 0; i < n; ++i) {
                out[i] = evaluate<T>(UDA_DIM_METHOD_LINEAR_FMA, offs[0], ints[0], i);
            }
            break;
        default:
            break; // rejected by validate_model
    }
}

template <typename T>
int decompress(DIMS* ddim)
{
    if (int err = validate_model<T>(ddim)) {
        return err;
    }

    if (ddim->dim == nullptr) {
        if ((ddim->dim = (char*)malloc(static_cast<size_t>(ddim->dim_n) * sizeof(T))) == nullptr) {
            return UNCOMPRESS_ALLOCATING_HEAP;
        }
    }

    decode_into<T>(ddim, reinterpret_cast<T*>(ddim->dim));
    return 0;
}

// Does a decoder from before protocol 11 (cases 0-3 only, native type arithmetic, no 64-bit types) reproduce, bit
// for bit, what a protocol 11 decoder makes of this validated model? Where it does not, the model must not be sent
// to such a peer.
template <typename T>
bool legacy_reproduces(const DIMS* ddim)
{
    const int n = ddim->dim_n;
    if (n <= 0) {
        return true;
    }
    const T* offs = reinterpret_cast<const T*>(ddim->offs);
    const T* ints = reinterpret_cast<const T*>(ddim->ints);

    std::vector<T> reference(static_cast<size_t>(n));
    decode_into<T>(ddim, reference.data());

    // Legacy methods 1 and 3 compute offs + (T)j * ints in T. For integers that is exact provided neither (T)j nor
    // the product leaves T (the index is truncated to T first); for floating point a compiler may or may not have
    // fused it, so both evaluations must agree with the reference.
    auto domain_ok = [&]([[maybe_unused]] T off, [[maybe_unused]] T step, int count, [[maybe_unused]] const T* expected) {
        if constexpr (std::is_integral_v<T>) {
            const double last = static_cast<double>(count - 1);
            const double product = std::fabs(static_cast<double>(step)) * last;
            return count <= 0 || (last < int_upper_exclusive<T>() && product <= MAX_EXACT_INT
                                  && product < int_upper_exclusive<T>()
                                  && std::fabs(static_cast<double>(off)) + product <= MAX_EXACT_INT);
        } else {
            for (int j = 0; j < count; ++j) {
                const T unfused = to_type<T>(linear_unfused(static_cast<T>(off), static_cast<T>(step), static_cast<T>(j)));
                if (!identical(unfused, expected[j])) {
                    return false;
                }
            }
            return true;
        }
    };

    switch (ddim->method) {
        case 0:
            return legacy_walk<T>(ddim->dim0, ddim->diff, n,
                                  [&reference](int i, T value) { return identical(value, reference[i]); });
        case 1: {
            int k = 0;
            for (unsigned int d = 0; d < ddim->udoms; ++d) {
                if (!domain_ok(offs[d], ints[d], ddim->sams[d], reference.data() + k)) {
                    return false;
                }
                k += ddim->sams[d];
            }
            return true;
        }
        case 2:
            return true;
        case 3:
            return domain_ok(offs[0], ints[0], n, reference.data());
        default:
            return false; // method 4 (and anything unknown) does not exist for them
    }
}

// Is `corrected`, a model of the same method and domains as `original`, exactly the correction of its values? Both are
// valid models. The values are compared in blocks, so the dimension is never held in memory.
template <typename T>
bool corrected_model_exact(const DIMS* original, const DIMS* corrected, const DimCorrection& correct)
{
    constexpr size_t BLOCK = 1024;
    std::vector<T> expected;
    std::vector<T> actual;
    expected.reserve(BLOCK);
    actual.reserve(BLOCK);

    auto compare = [&]() {
        const bool same = expected.empty() ||
                          (correct(reinterpret_cast<char*>(expected.data()), static_cast<int>(expected.size())) &&
                           std::memcmp(expected.data(), actual.data(), expected.size() * sizeof(T)) == 0);
        expected.clear();
        actual.clear();
        return same;
    };
    auto domain = [&](int method, double origin, double step, double new_origin, double new_step, int count) {
        for (int i = 0; i < count; ++i) {
            expected.push_back(evaluate<T>(method, origin, step, i));
            actual.push_back(evaluate<T>(method, new_origin, new_step, i));
            if (expected.size() == BLOCK && !compare()) {
                return false;
            }
        }
        return true;
    };

    const T* offs = reinterpret_cast<const T*>(original->offs);
    const T* ints = reinterpret_cast<const T*>(original->ints);
    const T* new_offs = reinterpret_cast<const T*>(corrected->offs);
    const T* new_ints = reinterpret_cast<const T*>(corrected->ints);

    switch (original->method) {
        case UDA_DIM_METHOD_LINEAR:
        case UDA_DIM_METHOD_LINEAR_FMA:
            return domain(original->method, original->dim0, original->diff, corrected->dim0, corrected->diff,
                          original->dim_n) && compare();
        case 1:
            for (unsigned int d = 0; d < original->udoms; ++d) {
                if (!domain(UDA_DIM_METHOD_LINEAR_FMA, offs[d], ints[d], new_offs[d], new_ints[d], original->sams[d])) {
                    return false;
                }
            }
            return compare();
        case 3:
            return domain(UDA_DIM_METHOD_LINEAR_FMA, offs[0], ints[0], new_offs[0], new_ints[0], original->dim_n)
                   && compare();
        default:
            return false;
    }
}

template <typename T> struct Compress {
    static int call(DIMS* d, bool legacy_client) { return compress<T>(d, legacy_client); }
};

template <typename T> struct Decompress {
    static int call(DIMS* d, bool) { return decompress<T>(d); }
};

template <typename T> struct Validate {
    static int call(DIMS* d, bool) { return validate_model<T>(d); }
};

template <typename T> struct LegacyReproduces {
    static int call(DIMS* d, bool) { return legacy_reproduces<T>(d) ? 0 : 1; }
};

template <typename T> struct CorrectedModelExact {
    static int call(DIMS* d, bool, const DIMS* corrected, const DimCorrection& correct)
    {
        return corrected_model_exact<T>(d, corrected, correct) ? 0 : 1;
    }
};

template <template <typename> class F, typename... Args>
int dispatch(DIMS* ddim, bool legacy_client, int unsupported, const Args&... args)
{
    switch (ddim->data_type) {
        // UDA_TYPE_CHAR is a signed 8-bit integer to the codec on every platform (plain char is unsigned on some).
        case UDA_TYPE_CHAR:             return F<signed char>::call(ddim, legacy_client, args...);
        case UDA_TYPE_SHORT:            return F<short>::call(ddim, legacy_client, args...);
        case UDA_TYPE_INT:              return F<int>::call(ddim, legacy_client, args...);
        case UDA_TYPE_LONG:             return F<long>::call(ddim, legacy_client, args...);
        case UDA_TYPE_LONG64:           return F<int64_t>::call(ddim, legacy_client, args...);
        case UDA_TYPE_FLOAT:            return F<float>::call(ddim, legacy_client, args...);
        case UDA_TYPE_DOUBLE:           return F<double>::call(ddim, legacy_client, args...);
        case UDA_TYPE_UNSIGNED_CHAR:    return F<unsigned char>::call(ddim, legacy_client, args...);
        case UDA_TYPE_UNSIGNED_SHORT:   return F<unsigned short>::call(ddim, legacy_client, args...);
        case UDA_TYPE_UNSIGNED_INT:     return F<unsigned int>::call(ddim, legacy_client, args...);
        case UDA_TYPE_UNSIGNED_LONG:    return F<unsigned long>::call(ddim, legacy_client, args...);
        case UDA_TYPE_UNSIGNED_LONG64:  return F<uint64_t>::call(ddim, legacy_client, args...);
        default:                        return unsupported;
    }
}

} // anon namespace

int compressDimForProtocol(DIMS* ddim, int protocolVersion)
{
    if (!ddim || !ddim->dim || ddim->compressed) {
        return 1;
    }

    const bool legacy_client = protocolVersion < UDA_PROTOCOL_2_10;
    if (legacy_client
        && (ddim->data_type == UDA_TYPE_LONG64 || ddim->data_type == UDA_TYPE_UNSIGNED_LONG64)) {
        return 1; // legacy clients cannot decompress 64-bit dimensions
    }
    if (legacy_client && ddim->data_type == UDA_TYPE_CHAR) {
        return 1; // legacy clients decode with the platform's plain char, which may be unsigned
    }

    return dispatch<Compress>(ddim, legacy_client, 1);
}

int compressDim(DIMS* ddim)
{
    return compressDimForProtocol(ddim, UDA_PROTOCOL_2_10);
}

int uncompressDim(DIMS* ddim)
{
    if (!ddim || ddim->compressed == 0) {
        return 0;
    }
    if (ddim->dim_n <= 0) {
        return ddim->dim_n == 0 ? 0 : UNCOMPRESS_INVALID_MODEL;
    }

    return dispatch<Decompress>(ddim, false, UNKNOWN_DATA_TYPE);
}

int expandDim(DIMS* ddim)
{
    if (!ddim || ddim->compressed == 0) {
        return 0;
    }

    if (int err = uncompressDim(ddim)) {
        return err;
    }

    ddim->compressed = 0;
    ddim->method = 0;
    ddim->udoms = 0;

    free(ddim->sams);
    free(ddim->offs);
    free(ddim->ints);
    ddim->sams = nullptr;
    ddim->offs = nullptr;
    ddim->ints = nullptr;

    return 0;
}

int validateDim(DIMS* ddim)
{
    if (!ddim || ddim->compressed == 0) {
        return 0;
    }
    if (ddim->dim_n <= 0) {
        return ddim->dim_n == 0 ? 0 : UNCOMPRESS_INVALID_MODEL;
    }

    return dispatch<Validate>(ddim, false, UNKNOWN_DATA_TYPE);
}

const char* receivedDimErrorMessage(const DIMS* ddim, int err, int protocolVersion)
{
    // UDA_TYPE_CHAR is signed to this release. A server older than 2.10 used its platform's plain char, and where that is
    // unsigned it sends models of values above 127, which cannot be told from corrupt ones: they are refused, but the
    // user can be told what to do about it.
    const double last = ddim->dim0 + static_cast<double>(ddim->dim_n - 1) * ddim->diff;
    if (err == UNCOMPRESS_INVALID_MODEL && protocolVersion < UDA_PROTOCOL_2_10 && ddim->data_type == UDA_TYPE_CHAR
        && ddim->method == UDA_DIM_METHOD_LINEAR && (ddim->dim0 > 127.0 || last > 127.0)) {
        return "Unable to uncompress received dimension data: the server is older than 2.10 and sent a char dimension "
               "with values above 127, which this client cannot read. Server version 2.10 or later is required";
    }
    return "Unable to uncompress received dimension data";
}

bool correctedModelIsExact(DIMS* original, DIMS* corrected, const DimCorrection& correct)
{
    if (original->method != corrected->method || original->dim_n != corrected->dim_n ||
        validateDim(original) != 0 || validateDim(corrected) != 0) {
        return false;
    }
    return dispatch<CorrectedModelExact>(original, false, 1, static_cast<const DIMS*>(corrected), correct) == 0;
}

int prepareDimsForClient(DATA_BLOCK* data_block)
{
    if (!data_block) {
        return 0;
    }

    // A request that failed part way can leave a rank with no dimensions allocated. With no data that is an empty
    // block: say so by clearing the rank. With data it is a block that cannot be sent (see checkDimsBeforeProcessing).
    if (data_block->rank > 0 && data_block->dims == nullptr) {
        if (data_block->data_n == 0) {
            data_block->rank = 0;
            return 0;
        }
        data_block->data_n = 0;
        data_block->rank = 0;
        return UNCOMPRESS_INVALID_MODEL;
    }

    for (unsigned int i = 0; i < data_block->rank; i++) {
        if (int err = validateDim(&data_block->dims[i])) {
            // The protocol layer writes the data header before the dimensions, so a model found invalid later would
            // truncate the record mid-stream. Send the block as an empty one instead (no data, no dimensions).
            data_block->data_n = 0;
            return err;
        }
    }

    return 0;
}

namespace {

bool legacy_peer_reproduces(DIMS* ddim)
{
    if (ddim->data_type == UDA_TYPE_LONG64 || ddim->data_type == UDA_TYPE_UNSIGNED_LONG64) {
        return false; // legacy clients cannot decompress 64-bit dimensions
    }
    if (ddim->data_type == UDA_TYPE_CHAR) {
        return false; // legacy clients decode with the platform's plain char, which may be unsigned
    }
    return dispatch<LegacyReproduces>(ddim, true, 1) == 0;
}

} // anon namespace

namespace {

// UDA_TYPE_LONG and UDA_TYPE_UNSIGNED_LONG travel as 32 bits (xdr_long, xdr_u_long), whatever the size of the sender's
// long: a value outside that range is written cut short and the transfer still succeeds. Where long is 64 bits, an
// array holding such a value is sent as the 64-bit type instead, which the receiver allocates and decodes by its type
// code. Values that fit keep the type, and so the wire bytes, they always had.
//
// A peer older than 2.10 reads a LONG without extending its sign, so for such a peer an array with a negative LONG does
// not fit either (nativeLongSendType).
thread_local bool sending_to_cache = false;

template <typename T>
bool any_beyond_32_bits(const char* data, size_t n)
{
    if (data == nullptr) {
        return false;
    }
    const T* x = reinterpret_cast<const T*>(data);
    for (size_t i = 0; i < n; ++i) {
        if constexpr (std::is_signed_v<T>) {
            if (x[i] < INT32_MIN || x[i] > INT32_MAX) {
                return true;
            }
        } else if (x[i] > UINT32_MAX) {
            return true;
        }
    }
    return false;
}

bool any_beyond_32_bits(int type, const char* data, size_t n)
{
    if constexpr (sizeof(long) > 4) {
        if (type == UDA_TYPE_LONG) {
            return any_beyond_32_bits<long>(data, n);
        }
        if (type == UDA_TYPE_UNSIGNED_LONG) {
            return any_beyond_32_bits<unsigned long>(data, n);
        }
    }
    return false;
}

// The 64-bit type with the layout of a native long type: only called for UDA_TYPE_LONG and UDA_TYPE_UNSIGNED_LONG
int wide_type_of(int type)
{
    return type == UDA_TYPE_LONG ? UDA_TYPE_LONG64 : UDA_TYPE_UNSIGNED_LONG64;
}

// A model that is kept compressed carries long arrays too (methods 1 to 3), written 32 bits wide
bool model_needs_wide_type(const DIMS* ddim, bool old_peer)
{
    if (ddim->method < 1 || ddim->method > 3) {
        return false;
    }
    const size_t n = ddim->method == 3 ? 1 : ddim->udoms;
    if (old_peer && uda::nativeLongSendType(ddim->data_type, ddim->offs, ddim->method != 2 ? ddim->ints : nullptr, n)
                    != ddim->data_type) {
        return true;
    }
    return any_beyond_32_bits(ddim->data_type, ddim->offs, n) ||
           (ddim->method != 2 && any_beyond_32_bits(ddim->data_type, ddim->ints, n));
}

void widen_for_wire(DIMS* ddim, bool old_peer)
{
    const size_t n = ddim->dim_n > 0 ? static_cast<size_t>(ddim->dim_n) : 0;
    if (old_peer) {
        if (!ddim->compressed) {
            ddim->data_type = uda::nativeLongSendType(ddim->data_type, ddim->dim, nullptr, n);
        }
        ddim->error_type = uda::nativeLongSendType(ddim->error_type, ddim->errhi,
                                                   ddim->errasymmetry ? ddim->errlo : nullptr, n);
        return;
    }
    if (!ddim->compressed && any_beyond_32_bits(ddim->data_type, ddim->dim, n)) {
        ddim->data_type = wide_type_of(ddim->data_type);
    }
    if (any_beyond_32_bits(ddim->error_type, ddim->errhi, n) ||
        (ddim->errasymmetry && any_beyond_32_bits(ddim->error_type, ddim->errlo, n))) {
        ddim->error_type = wide_type_of(ddim->error_type);
    }
}

} // anon namespace

CacheDimScope::CacheDimScope() : saved_(sending_to_cache)
{
    sending_to_cache = true;
}

CacheDimScope::~CacheDimScope()
{
    sending_to_cache = saved_;
}

struct DimSendState {
    std::vector<DIMS> saved;            // the dimensions as they were before preparation
    std::vector<char*> temporaries;     // arrays allocated to send an expanded model
};

DimSendState* beginDimSend(DATA_BLOCK* data_block, int protocolVersion, int* err)
{
    *err = 0;
    auto* state = new DimSendState;
    const unsigned int rank = data_block->dims ? data_block->rank : 0;
    state->saved.assign(data_block->dims, data_block->dims + rank);
    state->temporaries.assign(rank, nullptr);

    const bool compress_requested = data_block->client_block.compressDim != 0;
    const bool old_peer = protocolVersion < UDA_PROTOCOL_2_10 && !sending_to_cache;

    for (unsigned int i = 0; i < rank; i++) {
        DIMS* ddim = &data_block->dims[i];

        if (!ddim->compressed) {
            if (compress_requested) {
                compressDimForProtocol(ddim, protocolVersion);     // Minimise Data Transfer if Regular
            }
            continue;
        }

        // Already compressed (by a plugin, or received compressed and forwarded): send the model as it is only if
        // the client asked for compression and the receiving decoder reproduces it exactly.
        bool expand = !compress_requested || model_needs_wide_type(ddim, old_peer);
        if (!expand && protocolVersion < UDA_PROTOCOL_2_10 && ddim->dim_n > 0) {
            expand = validateDim(ddim) != 0 || !legacy_peer_reproduces(ddim);
        }
        if (!expand) {
            continue;
        }

        DIMS expanded = *ddim;
        expanded.dim = nullptr;
        if (expanded.dim_n > 0) {
            if (int dim_err = uncompressDim(&expanded)) {
                *err = dim_err;
                continue;
            }
        }
        expanded.compressed = 0;
        expanded.method = 0;
        expanded.udoms = 0;
        expanded.sams = nullptr;
        expanded.offs = nullptr;
        expanded.ints = nullptr;
        state->temporaries[i] = expanded.dim;
        *ddim = expanded;
    }

    // Sent as 32 bits unless the type says otherwise: say so for the arrays that would be cut, or lose their signs
    for (unsigned int i = 0; i < rank; i++) {
        widen_for_wire(&data_block->dims[i], old_peer);
    }

    return state;
}

void endDimSend(DATA_BLOCK* data_block, DimSendState* state)
{
    if (!state) {
        return;
    }
    for (size_t i = 0; i < state->saved.size(); i++) {
        free(state->temporaries[i]);
        data_block->dims[i] = state->saved[i];
    }
    delete state;
}
