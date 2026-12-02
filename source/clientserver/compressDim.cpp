#include "compressDim.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

#include <clientserver/udaTypes.h>

#include "udaErrors.h"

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

// Reproduce the decoder shipped in clients older than UDA_PROTOCOL_VERSION_LOSSLESS_DIMS:
// cumulative addition in the native type of a step truncated to that type.
template <typename T>
bool legacy_decoder_exact(const T* x, int n, double origin, double step)
{
    if (std::is_unsigned_v<T> && step < 0.0) {
        return false; // the legacy decoder converts a negative double to an unsigned type (undefined)
    }
    const T diff = static_cast<T>(step);
    T value = static_cast<T>(origin);
    if (!identical(value, x[0])) {
        return false;
    }
    for (int i = 1; i < n; ++i) {
        value = static_cast<T>(value + diff);
        if (!identical(value, x[i])) {
            return false;
        }
    }
    return true;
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
        if (step == 0.0) {
            continue;
        }
        for (int m = 0; m < n_methods; ++m) {
            const int method = modern_methods[m];
            const bool exact = legacy_client
                               ? legacy_decoder_exact(x, n, origin, step)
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

    auto linear_in_range = [](double origin, double step, int count) {
        // The step need not be a value of T (e.g. a negative step for an unsigned type), but it must be finite,
        // and within range of the floating point type it is converted to for evaluation.
        const bool step_ok = std::is_integral_v<T> ? std::isfinite(step) : representable<T>(step);
        if (!representable<T>(origin) || !step_ok) {
            return false;
        }
        return count <= 0 || representable<T>(origin + static_cast<double>(count - 1) * step);
    };

    switch (ddim->method) {
        case UDA_DIM_METHOD_LINEAR:
        case UDA_DIM_METHOD_LINEAR_FMA:
            return linear_in_range(ddim->dim0, ddim->diff, n) ? 0 : UNCOMPRESS_INVALID_MODEL;
        case 1: {
            if (ddim->udoms > 0 && (ddim->sams == nullptr || offs == nullptr || ints == nullptr)) {
                return UNCOMPRESS_INVALID_MODEL;
            }
            int64_t total = 0;
            for (unsigned int d = 0; d < ddim->udoms; ++d) {
                if (ddim->sams[d] < 0
                    || !linear_in_range(static_cast<double>(offs[d]), static_cast<double>(ints[d]), ddim->sams[d])) {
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
            return linear_in_range(static_cast<double>(offs[0]), static_cast<double>(ints[0]), n)
                   ? 0 : UNCOMPRESS_INVALID_MODEL;
        default:
            return UNCOMPRESS_UNKNOWN_METHOD;
    }
}

template <typename T>
int decompress(DIMS* ddim)
{
    if (int err = validate_model<T>(ddim)) {
        return err;
    }

    const int n = ddim->dim_n;

    if (ddim->dim == nullptr) {
        if ((ddim->dim = (char*)malloc(static_cast<size_t>(n) * sizeof(T))) == nullptr) {
            return UNCOMPRESS_ALLOCATING_HEAP;
        }
    }
    T* out = reinterpret_cast<T*>(ddim->dim);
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

    return 0;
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

template <template <typename> class F>
int dispatch(DIMS* ddim, bool legacy_client, int unsupported)
{
    switch (ddim->data_type) {
        case UDA_TYPE_CHAR:             return F<char>::call(ddim, legacy_client);
        case UDA_TYPE_SHORT:            return F<short>::call(ddim, legacy_client);
        case UDA_TYPE_INT:              return F<int>::call(ddim, legacy_client);
        case UDA_TYPE_LONG:             return F<long>::call(ddim, legacy_client);
        case UDA_TYPE_LONG64:           return F<int64_t>::call(ddim, legacy_client);
        case UDA_TYPE_FLOAT:            return F<float>::call(ddim, legacy_client);
        case UDA_TYPE_DOUBLE:           return F<double>::call(ddim, legacy_client);
        case UDA_TYPE_UNSIGNED_CHAR:    return F<unsigned char>::call(ddim, legacy_client);
        case UDA_TYPE_UNSIGNED_SHORT:   return F<unsigned short>::call(ddim, legacy_client);
        case UDA_TYPE_UNSIGNED_INT:     return F<unsigned int>::call(ddim, legacy_client);
        case UDA_TYPE_UNSIGNED_LONG:    return F<unsigned long>::call(ddim, legacy_client);
        case UDA_TYPE_UNSIGNED_LONG64:  return F<uint64_t>::call(ddim, legacy_client);
        default:                        return unsupported;
    }
}

} // anon namespace

int compressDimForProtocol(DIMS* ddim, int protocolVersion)
{
    if (!ddim || !ddim->dim || ddim->compressed) {
        return 1;
    }

    const bool legacy_client = protocolVersion < UDA_PROTOCOL_VERSION_LOSSLESS_DIMS;
    if (legacy_client
        && (ddim->data_type == UDA_TYPE_LONG64 || ddim->data_type == UDA_TYPE_UNSIGNED_LONG64)) {
        return 1; // legacy clients cannot decompress 64-bit dimensions
    }

    return dispatch<Compress>(ddim, legacy_client, 1);
}

int compressDim(DIMS* ddim)
{
    return compressDimForProtocol(ddim, UDA_PROTOCOL_VERSION_LOSSLESS_DIMS);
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

int prepareDimsForClient(DATA_BLOCK* data_block)
{
    if (!data_block) {
        return 0;
    }

    for (unsigned int i = 0; i < data_block->rank; i++) {
        DIMS* dim = &data_block->dims[i];
        const int err = data_block->client_block.compressDim ? validateDim(dim) : expandDim(dim);
        if (err != 0) {
            return err;
        }
    }

    return 0;
}

void compressDimsForSend(DATA_BLOCK* data_block, int protocolVersion)
{
    if (!data_block || !data_block->client_block.compressDim) {
        return;
    }

    for (unsigned int i = 0; i < data_block->rank; i++) {
        compressDimForProtocol(&data_block->dims[i], protocolVersion);     // Minimise Data Transfer if Regular
    }
}
