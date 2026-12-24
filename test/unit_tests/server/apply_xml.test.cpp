// Time offset and dimension calibration corrections on a dimension that is already compressed (a plugin supplied
// model): method 4 (fma linear) is the same linear model as method 0, so it must be corrected the same way.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <clientserver/compressDimInternal.h>
#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/parseXML.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <server/applyXML.h>

namespace {

DATA_BLOCK make_block(int method)
{
    DATA_BLOCK db;
    initDataBlock(&db);
    db.rank = 1;
    db.order = 0;
    db.data_type = UDA_TYPE_DOUBLE;
    db.data_n = 10;
    db.data = static_cast<char*>(calloc(10, sizeof(double)));
    db.dims = static_cast<DIMS*>(malloc(sizeof(DIMS)));
    initDimBlock(db.dims);
    db.dims[0].dim_n = 10;
    db.dims[0].data_type = UDA_TYPE_DOUBLE;
    db.dims[0].compressed = 1;
    db.dims[0].method = method;
    db.dims[0].dim0 = 1.0;
    db.dims[0].diff = 2.0;
    return db;
}

int apply(DATA_BLOCK& db, ACTION& action)
{
    ACTIONS actions;
    actions.nactions = 1;
    actions.action = &action;
    CLIENT_BLOCK client_block;
    initClientBlock(&client_block, 0, "");
    DATA_SOURCE data_source;
    SIGNAL signal;
    SIGNAL_DESC signal_desc;
    initDataSource(&data_source);
    initSignal(&signal);
    initSignalDesc(&signal_desc);
    return serverApplySignalXML(client_block, &data_source, &signal, &signal_desc, &db, actions);
}

void release(DATA_BLOCK& db)
{
    free(db.data);
    free(db.dims);
}

} // namespace

TEST_CASE("a time offset moves the origin of a method 4 dimension as it does method 0", "[applyXML]")
{
    for (int method : {UDA_DIM_METHOD_LINEAR, UDA_DIM_METHOD_LINEAR_FMA}) {
        CAPTURE(method);
        DATA_BLOCK db = make_block(method);
        ACTION action;
        initAction(&action);
        action.actionType = UDA_TIME_OFFSET_TYPE;
        action.inRange = 1;
        action.actionId = 1;
        action.timeoffset.method = 0;
        action.timeoffset.offset = 5.0;
        action.timeoffset.interval = 0.0;
        apply(db, action);
        CHECK(db.dims[0].dim0 == 6.0);
        CHECK(db.dims[0].diff == 2.0);
        CHECK(db.dims[0].method == method);
        release(db);
    }
}

TEST_CASE("a time offset is refused when the signal has no dimension with the number of its time dimension", "[applyXML]")
{
    for (int method : {0, 1, 2}) {
        for (int order : {1, 100}) {
            CAPTURE(method, order);
            DATA_BLOCK db = make_block(UDA_DIM_METHOD_LINEAR);
            db.order = order;
            ACTION action;
            initAction(&action);
            action.actionType = UDA_TIME_OFFSET_TYPE;
            action.inRange = 1;
            action.actionId = 1;
            action.timeoffset.method = method;
            action.timeoffset.offset = 5.0;
            action.timeoffset.interval = 3.0;
            CHECK(apply(db, action) != 0);
            CHECK(db.dims[0].dim0 == 1.0);
            CHECK(db.dims[0].diff == 2.0);

            // nothing to correct, or no time dimension: not an error
            action.timeoffset.offset = 0.0;
            action.timeoffset.interval = 0.0;
            CHECK(apply(db, action) == 0);
            action.timeoffset.offset = 5.0;
            action.timeoffset.interval = 3.0;
            db.order = -1;
            CHECK(apply(db, action) == 0);
            CHECK(db.dims[0].dim0 == 1.0);
            release(db);
        }
    }
}

TEST_CASE("a dimension calibration scales and shifts a method 4 dimension as it does method 0", "[applyXML]")
{
    for (int method : {UDA_DIM_METHOD_LINEAR, UDA_DIM_METHOD_LINEAR_FMA}) {
        CAPTURE(method);
        DATA_BLOCK db = make_block(method);
        DIMENSION dimension;
        dimension = {};
        dimension.dimType = UDA_DIM_CALIBRATION_TYPE;
        dimension.dimid = 0;
        dimension.dimcalibration.factor = 3.0;
        dimension.dimcalibration.offset = 0.5;
        ACTION action;
        initAction(&action);
        action.actionType = UDA_CALIBRATION_TYPE;
        action.inRange = 1;
        action.actionId = 1;
        action.calibration.factor = 1.0;
        action.calibration.offset = 0.0;
        action.calibration.invert = 0;
        snprintf(action.calibration.target, sizeof(action.calibration.target), "data");
        action.calibration.ndimensions = 1;
        action.calibration.dimensions = &dimension;
        apply(db, action);
        CHECK(db.dims[0].diff == 6.0);
        CHECK(db.dims[0].dim0 == 3.5);      // 3 * 1 + 0.5: the origin is scaled like every other value
        CHECK(db.dims[0].method == method);
        release(db);
    }
}

namespace {

// A block whose time dimension holds the given 64-bit integers, as an array or as a method 1 model of one domain each
template <typename T>
DATA_BLOCK make_integer_block(int type, const std::vector<T>& values, bool model)
{
    DATA_BLOCK db = make_block(0);
    DIMS& dim = db.dims[0];
    const size_t n = values.size();
    dim.data_type = type;
    dim.dim_n = static_cast<int>(n);
    dim.compressed = model ? 1 : 0;
    dim.method = model ? 1 : 0;
    char* copy = static_cast<char*>(malloc(n * sizeof(T)));
    memcpy(copy, values.data(), n * sizeof(T));
    if (model) {
        dim.udoms = static_cast<unsigned int>(n);
        dim.offs = copy;
        dim.ints = static_cast<char*>(calloc(n, sizeof(T)));
        dim.sams = static_cast<int*>(malloc(n * sizeof(int)));
        std::fill(dim.sams, dim.sams + n, 1);
    } else {
        dim.dim = copy;
    }
    return db;
}

template <typename T>
std::vector<T> take_dimension(DATA_BLOCK& db)
{
    DIMS& dim = db.dims[0];
    REQUIRE(expandDim(&dim) == 0);
    std::vector<T> values(static_cast<size_t>(dim.dim_n));
    memcpy(values.data(), dim.dim, values.size() * sizeof(T));
    free(dim.dim);
    release(db);
    return values;
}

ACTION time_offset(double offset)
{
    ACTION action;
    initAction(&action);
    action.actionType = UDA_TIME_OFFSET_TYPE;
    action.inRange = 1;
    action.actionId = 1;
    action.timeoffset.method = 0;
    action.timeoffset.offset = offset;
    action.timeoffset.interval = 0.0;
    return action;
}

int errors_reported()
{
    UDA_ERROR_STACK errors;
    errors.nerrors = 0;
    concatUdaError(&errors);
    closeUdaError();
    return static_cast<int>(errors.nerrors);
}

} // namespace

TEST_CASE("a time offset is applied exactly to a 64-bit integer dimension", "[applyXML]")
{
    const std::vector<int64_t> values = {-5, 0, (INT64_C(1) << 60) + 1, 7};
    const std::vector<uint64_t> large = {5, (UINT64_C(1) << 63) + 3, 1000};
    for (bool model : {false, true}) {
        CAPTURE(model);
        closeUdaError();
        for (double offset : {5.0, -3.0}) {
            CAPTURE(offset);
            const auto whole = static_cast<int64_t>(offset);
            if (!model) {       // a model with values that large is not valid: its arithmetic is in double
                DATA_BLOCK db = make_integer_block(UDA_TYPE_LONG64, values, false);
                ACTION action = time_offset(offset);
                apply(db, action);
                CHECK(take_dimension<int64_t>(db) == std::vector<int64_t>{-5 + whole, whole, values[2] + whole, 7 + whole});
                db = make_integer_block(UDA_TYPE_UNSIGNED_LONG64, large, false);
                apply(db, action);
                const auto shift = static_cast<uint64_t>(whole);
                CHECK(take_dimension<uint64_t>(db) == std::vector<uint64_t>{large[0] + shift, large[1] + shift, large[2] + shift});
            } else {
                DATA_BLOCK db = make_integer_block<int64_t>(UDA_TYPE_LONG64, {-5, 0, 100, 7}, true);
                ACTION action = time_offset(offset);
                apply(db, action);
                CHECK(take_dimension<int64_t>(db) == std::vector<int64_t>{-5 + whole, whole, 100 + whole, 7 + whole});
            }
            CHECK(errors_reported() == 0);
        }
    }
}

TEST_CASE("a time offset that a 64-bit integer dimension cannot hold is an error", "[applyXML]")
{
    closeUdaError();
    ACTION too_large = time_offset(1e30);
    ACTION up = time_offset(10.0);
    ACTION down = time_offset(-10.0);

    DATA_BLOCK db = make_integer_block<int64_t>(UDA_TYPE_LONG64, {1, 2}, false);
    CHECK(apply(db, too_large) != 0);
    CHECK(errors_reported() == 1);
    take_dimension<int64_t>(db);

    db = make_integer_block<int64_t>(UDA_TYPE_LONG64, {1, INT64_MAX - 5}, false);
    CHECK(apply(db, up) != 0);
    CHECK(errors_reported() == 1);
    take_dimension<int64_t>(db);

    db = make_integer_block<uint64_t>(UDA_TYPE_UNSIGNED_LONG64, {100, 5}, false);
    CHECK(apply(db, down) != 0);
    CHECK(errors_reported() == 1);
    take_dimension<uint64_t>(db);
}

TEST_CASE("a dimension calibration is applied to a 64-bit integer model", "[applyXML]")
{
    closeUdaError();
    DIMENSION dimension = {};
    dimension.dimType = UDA_DIM_CALIBRATION_TYPE;
    dimension.dimid = 0;
    dimension.dimcalibration.factor = 3.0;
    dimension.dimcalibration.offset = 10.0;
    ACTION action;
    initAction(&action);
    action.actionType = UDA_CALIBRATION_TYPE;
    action.inRange = 1;
    action.actionId = 1;
    action.calibration.factor = 1.0;
    action.calibration.offset = 0.0;
    action.calibration.invert = 0;
    snprintf(action.calibration.target, sizeof(action.calibration.target), "data");
    action.calibration.ndimensions = 1;
    action.calibration.dimensions = &dimension;
    for (bool model : {false, true}) {
        CAPTURE(model);
        DATA_BLOCK db = make_integer_block<int64_t>(UDA_TYPE_LONG64, {-5, 0, 100}, model);
        apply(db, action);
        CHECK(take_dimension<int64_t>(db) == std::vector<int64_t>{-5, 10, 310});
        db = make_integer_block<uint64_t>(UDA_TYPE_UNSIGNED_LONG64, {5, 0, 100}, model);
        apply(db, action);
        CHECK(take_dimension<uint64_t>(db) == std::vector<uint64_t>{25, 10, 310});
    }
    CHECK(errors_reported() == 0);
}

namespace {

// A calibration of the first dimension only
struct DimensionCalibration {
    DIMENSION dimension = {};
    ACTION action;

    DimensionCalibration(double factor, double offset)
    {
        dimension.dimType = UDA_DIM_CALIBRATION_TYPE;
        dimension.dimid = 0;
        dimension.dimcalibration.factor = factor;
        dimension.dimcalibration.offset = offset;
        initAction(&action);
        action.actionType = UDA_CALIBRATION_TYPE;
        action.inRange = 1;
        action.actionId = 1;
        action.calibration.factor = 1.0;
        action.calibration.offset = 0.0;
        action.calibration.invert = 0;
        snprintf(action.calibration.target, sizeof(action.calibration.target), "data");
        action.calibration.ndimensions = 1;
        action.calibration.dimensions = &dimension;
    }
};

template <typename T>
char* copy_of(const std::vector<T>& values)
{
    char* copy = static_cast<char*>(malloc(values.size() * sizeof(T)));
    memcpy(copy, values.data(), values.size() * sizeof(T));
    return copy;
}

template <typename T>
void check_single_domain(int type)
{
    CAPTURE(type);
    DATA_BLOCK db = make_block(3);
    DIMS& dim = db.dims[0];
    dim.dim_n = 4;
    dim.data_type = type;
    dim.udoms = 4;
    dim.offs = copy_of<T>({10, 7, 7, 7});
    dim.ints = copy_of<T>({2, 7, 7, 7});
    DimensionCalibration calibration(3.0, 1.0);
    CHECK(apply(db, calibration.action) == 0);
    REQUIRE(dim.compressed == 1);
    const T* offs = reinterpret_cast<const T*>(dim.offs);
    const T* ints = reinterpret_cast<const T*>(dim.ints);
    CHECK(ints[0] == 6);
    for (int i = 1; i < 4; i++) {
        CHECK(offs[i] == 7);
        CHECK(ints[i] == 7);
    }
    take_dimension<T>(db);
}

} // namespace

TEST_CASE("a dimension calibration uses only the elements that a method 3 model has", "[applyXML]")
{
    // The model is one origin and one step, whatever its count of points: here each is followed by other values
    check_single_domain<float>(UDA_TYPE_FLOAT);
    check_single_domain<double>(UDA_TYPE_DOUBLE);
    check_single_domain<signed char>(UDA_TYPE_CHAR);
    check_single_domain<short>(UDA_TYPE_SHORT);
    check_single_domain<int>(UDA_TYPE_INT);
    check_single_domain<long>(UDA_TYPE_LONG);
    check_single_domain<unsigned char>(UDA_TYPE_UNSIGNED_CHAR);
    check_single_domain<unsigned short>(UDA_TYPE_UNSIGNED_SHORT);
    check_single_domain<unsigned int>(UDA_TYPE_UNSIGNED_INT);
    check_single_domain<unsigned long>(UDA_TYPE_UNSIGNED_LONG);
}

namespace {

// A dimension of n points from origin, in the given form: an array (method -1) or a compression model. The array holds
// the values that the model gives.
template <typename T>
DATA_BLOCK make_dimension(int type, int method, double origin, double step, int n)
{
    DATA_BLOCK db = make_block(method < 0 ? 0 : method);
    DIMS& dim = db.dims[0];
    dim.data_type = type;
    dim.dim_n = n;
    dim.dim0 = origin;
    dim.diff = step;
    const T first = static_cast<T>(origin);
    const T by = static_cast<T>(step);
    if (method == 1) {
        const int half = n / 2;
        dim.udoms = 2;
        dim.sams = static_cast<int*>(malloc(2 * sizeof(int)));
        dim.sams[0] = half;
        dim.sams[1] = n - half;
        dim.offs = copy_of<T>({first, static_cast<T>(first + half * by)});
        dim.ints = copy_of<T>({by, by});
    } else if (method == 2) {
        std::vector<T> values;
        for (int i = 0; i < n; i++) {
            values.push_back(static_cast<T>(first + i * by));
        }
        dim.udoms = static_cast<unsigned int>(n);
        dim.offs = copy_of(values);
    } else if (method == 3) {
        dim.udoms = static_cast<unsigned int>(n);
        dim.offs = copy_of<T>({first});
        dim.ints = copy_of<T>({by});
    }
    if (method < 0) {
        REQUIRE(expandDim(&dim) == 0);
    }
    return db;
}

template <typename T>
void check_calibrated_axis(int type)
{
    for (int method = -1; method <= 4; method++) {
        CAPTURE(type, method);
        DATA_BLOCK db = make_dimension<T>(type, method, 10, 2, 4);
        DimensionCalibration calibration(3.0, 1.0);
        CHECK(apply(db, calibration.action) == 0);
        CHECK(take_dimension<T>(db) == std::vector<T>{31, 37, 43, 49});
    }
}

// The calibration of a compressed axis against that of an array of the same values. The model rounds its step once, so the
// difference is measured against the largest term of the arithmetic, and not against the result. Returns whether the axis
// is still compressed.
template <typename T>
bool compare_with_array(int type, int method, double origin, double step, int n, double factor, double offset, bool invert)
{
    CAPTURE(type, method, origin, step, n, factor, offset, invert);
    DATA_BLOCK model = make_dimension<T>(type, method, origin, step, n);
    DATA_BLOCK array = make_dimension<T>(type, method, origin, step, n);
    REQUIRE(expandDim(&array.dims[0]) == 0);
    DimensionCalibration calibration(factor, offset);
    calibration.dimension.dimcalibration.invert = invert ? 1 : 0;
    REQUIRE(apply(model, calibration.action) == 0);
    REQUIRE(apply(array, calibration.action) == 0);
    const bool compressed = model.dims[0].compressed != 0;
    const std::vector<T> a = take_dimension<T>(model);
    const std::vector<T> b = take_dimension<T>(array);
    REQUIRE(a.size() == b.size());
    if (compressed) {
        const double largest = std::max({std::fabs(factor * origin), std::fabs(factor * step * (n - 1)), std::fabs(offset)});
        double difference = 0.0;
        for (size_t i = 0; i < a.size(); i++) {
            difference = std::max(difference, std::fabs(static_cast<double>(a[i]) - static_cast<double>(b[i])));
        }
        CHECK(difference <= 4 * std::numeric_limits<T>::epsilon() * largest);
    } else {
        CHECK(memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
    }
    return compressed;
}

} // namespace

TEST_CASE("a compressed dimension is calibrated like the same dimension sent as an array", "[applyXML]")
{
    closeUdaError();
    check_calibrated_axis<float>(UDA_TYPE_FLOAT);
    check_calibrated_axis<double>(UDA_TYPE_DOUBLE);
    check_calibrated_axis<signed char>(UDA_TYPE_CHAR);
    check_calibrated_axis<short>(UDA_TYPE_SHORT);
    check_calibrated_axis<int>(UDA_TYPE_INT);
    check_calibrated_axis<long>(UDA_TYPE_LONG);
    check_calibrated_axis<int64_t>(UDA_TYPE_LONG64);
    check_calibrated_axis<unsigned char>(UDA_TYPE_UNSIGNED_CHAR);
    check_calibrated_axis<unsigned short>(UDA_TYPE_UNSIGNED_SHORT);
    check_calibrated_axis<unsigned int>(UDA_TYPE_UNSIGNED_INT);
    check_calibrated_axis<unsigned long>(UDA_TYPE_UNSIGNED_LONG);
    check_calibrated_axis<uint64_t>(UDA_TYPE_UNSIGNED_LONG64);
    CHECK(errors_reported() == 0);
}

TEST_CASE("a floating point model is kept by a calibration and agrees with the array within rounding", "[applyXML]")
{
    for (int method : {0, 1, 2, 3, 4}) {
        const bool kept = method != 2;      // method 2 holds the values: they are corrected as an array
        for (int n : {1, 10, 5000, 1000000}) {
            for (double factor : {1.0e-3, 2.0, -0.1, 1.0, 0.0}) {
                for (double offset : {0.0, 0.7}) {
                    if (factor == 1.0 && offset == 0.0) {
                        continue;
                    }
                    CHECK(compare_with_array<float>(UDA_TYPE_FLOAT, method, -0.1, 1.0e-4, n, factor, offset, false) == kept);
                    CHECK(compare_with_array<double>(UDA_TYPE_DOUBLE, method, -0.1, 1.0e-4, n, factor, offset, false) == kept);
                }
            }
        }
    }
}

TEST_CASE("a corrected model that the type cannot hold is not kept", "[applyXML]")
{
    for (int method : {0, 1, 3, 4}) {
        CAPTURE(method);
        // Beyond the range at the far end, and a step too small for the type
        CHECK_FALSE(compare_with_array<float>(UDA_TYPE_FLOAT, method, 1.0, 1.0e30, 100, 1.0e7, 0.0, false));
        CHECK_FALSE(compare_with_array<double>(UDA_TYPE_DOUBLE, method, 1.0, 1.0e300, 100, 1.0e7, 0.0, false));
        CHECK_FALSE(compare_with_array<float>(UDA_TYPE_FLOAT, method, 0.0, 1.0e-30, 100, 1.0e-15, 0.0, false));
        CHECK_FALSE(compare_with_array<double>(UDA_TYPE_DOUBLE, method, 0.0, 1.0e-300, 100, 1.0e-20, 0.0, false));
    }
}

TEST_CASE("a calibration that inverts a dimension is applied, with or without a factor", "[applyXML]")
{
    closeUdaError();
    for (int method = -1; method <= 4; method++) {
        CAPTURE(method);
        DimensionCalibration calibration(1.0, 0.0);
        calibration.dimension.dimcalibration.invert = 1;
        DATA_BLOCK db = make_dimension<double>(UDA_TYPE_DOUBLE, method, 1, 1, 4);
        CHECK(apply(db, calibration.action) == 0);
        CHECK(take_dimension<double>(db) == std::vector<double>{1.0, 0.5, 1.0 / 3.0, 0.25});
        db = make_dimension<float>(UDA_TYPE_FLOAT, method, 1, 1, 4);
        CHECK(apply(db, calibration.action) == 0);
        CHECK(take_dimension<float>(db) == std::vector<float>{1.0f, 0.5f, 1.0f / 3.0f, 0.25f});
        calibration.dimension.dimcalibration.factor = 2.0;
        db = make_dimension<double>(UDA_TYPE_DOUBLE, method, 1, 1, 4);
        CHECK(apply(db, calibration.action) == 0);
        CHECK(take_dimension<double>(db) == std::vector<double>{0.5, 0.25, 1.0 / 6.0, 0.125});
    }
    CHECK(errors_reported() == 0);
}

TEST_CASE("the calibration of an invalid dimension model is an error", "[applyXML]")
{
    closeUdaError();
    DATA_BLOCK db = make_dimension<double>(UDA_TYPE_DOUBLE, 1, 10, 2, 10);
    db.dims[0].sams[1] = 100;
    DimensionCalibration calibration(2.0, 0.0);
    CHECK(apply(db, calibration.action) != 0);
    CHECK(errors_reported() == 1);
    free(db.dims[0].sams);
    free(db.dims[0].offs);
    free(db.dims[0].ints);
    release(db);
}

namespace {

// The text of the one error reported
std::string error_text()
{
    UDA_ERROR_STACK errors;
    errors.nerrors = 0;
    concatUdaError(&errors);
    closeUdaError();
    return errors.nerrors == 1 ? errors.idamerror[0].msg : "";
}

template <typename T>
void check_offset_axis(int type)
{
    for (int method = -1; method <= 4; method++) {
        CAPTURE(type, method);
        DATA_BLOCK db = make_dimension<T>(type, method, 10, 2, 4);
        ACTION action = time_offset(5.0);
        CHECK(apply(db, action) == 0);
        CHECK(take_dimension<T>(db) == std::vector<T>{15, 17, 19, 21});
        CHECK(errors_reported() == 0);

        for (double offset : {5.75, -0.5, static_cast<double>(NAN)}) {
            CAPTURE(offset);
            db = make_dimension<T>(type, method, 10, 2, 4);
            action = time_offset(offset);
            CHECK(apply(db, action) != 0);
            CHECK(error_text().find("get_notoff") != std::string::npos);
            CHECK(take_dimension<T>(db) == std::vector<T>{10, 12, 14, 16});
        }

        // A new time axis from an offset and an interval
        for (auto [offset, interval] : {std::pair{5.0, 3.0}, {5.5, 3.0}, {5.0, 2.5}}) {
            CAPTURE(offset, interval);
            db = make_dimension<T>(type, method, 10, 2, 4);
            action = time_offset(offset);
            action.timeoffset.method = 1;
            action.timeoffset.interval = interval;
            if (offset == 5.0 && interval == 3.0) {
                CHECK(apply(db, action) == 0);
                CHECK(errors_reported() == 0);
                CHECK(take_dimension<T>(db) == std::vector<T>{5, 8, 11, 14});
            } else {
                CHECK(apply(db, action) != 0);
                CHECK(error_text().find("get_notoff") != std::string::npos);
                CHECK(take_dimension<T>(db) == std::vector<T>{10, 12, 14, 16});
            }
        }
    }
}

} // namespace

TEST_CASE("a time offset or interval with a fraction is refused for an integer dimension of any form", "[applyXML]")
{
    closeUdaError();
    check_offset_axis<signed char>(UDA_TYPE_CHAR);
    check_offset_axis<short>(UDA_TYPE_SHORT);
    check_offset_axis<int>(UDA_TYPE_INT);
    check_offset_axis<long>(UDA_TYPE_LONG);
    check_offset_axis<int64_t>(UDA_TYPE_LONG64);
    check_offset_axis<unsigned char>(UDA_TYPE_UNSIGNED_CHAR);
    check_offset_axis<unsigned short>(UDA_TYPE_UNSIGNED_SHORT);
    check_offset_axis<unsigned int>(UDA_TYPE_UNSIGNED_INT);
    check_offset_axis<unsigned long>(UDA_TYPE_UNSIGNED_LONG);
    check_offset_axis<uint64_t>(UDA_TYPE_UNSIGNED_LONG64);
}

TEST_CASE("a time offset is not lost on a linear model of large 64-bit integers", "[applyXML]")
{
    constexpr int64_t large = INT64_C(1) << 53;        // the next integer is not a double
    for (int method : {0, 4}) {
        CAPTURE(method);
        ACTION action = time_offset(1.0);
        DATA_BLOCK db = make_dimension<int64_t>(UDA_TYPE_LONG64, method, static_cast<double>(large), 2, 3);
        CHECK(apply(db, action) == 0);
        CHECK(take_dimension<int64_t>(db) == std::vector<int64_t>{large + 1, large + 3, large + 5});
    }
}

TEST_CASE("a linear integer model stays compressed after a time offset", "[applyXML]")
{
    DATA_BLOCK db = make_dimension<int>(UDA_TYPE_INT, 0, 10, 2, 100000);
    ACTION action = time_offset(-20.0);
    CHECK(apply(db, action) == 0);
    CHECK(db.dims[0].compressed == 1);
    CHECK(db.dims[0].dim0 == -10.0);
    release(db);
}

namespace {

// A calibration of the data and, for the target "all", their errors
ACTION data_calibration(double factor, double offset, const char* target = "data")
{
    ACTION action;
    initAction(&action);
    action.actionType = UDA_CALIBRATION_TYPE;
    action.inRange = 1;
    action.actionId = 1;
    action.calibration.factor = factor;
    action.calibration.offset = offset;
    action.calibration.invert = 0;
    snprintf(action.calibration.target, sizeof(action.calibration.target), "%s", target);
    action.calibration.ndimensions = 0;
    return action;
}

template <typename T>
DATA_BLOCK make_data(int type, const std::vector<T>& values)
{
    DATA_BLOCK db = make_block(0);
    free(db.data);
    db.data_type = type;
    db.data_n = static_cast<int>(values.size());
    db.data = copy_of(values);
    return db;
}

template <typename T>
std::vector<T> data_of(const DATA_BLOCK& db)
{
    const T* data = reinterpret_cast<const T*>(db.data);
    return {data, data + db.data_n};
}

template <typename T>
void check_fraction_refused(int type)
{
    CAPTURE(type);
    const std::vector<T> values = {1, 2, 3, 100};
    for (auto [factor, offset, invert] : {std::tuple{0.5, 0.0, 0}, {2.7, 0.0, 0}, {1.0, 0.9, 0}, {NAN, 0.0, 0}, {1.0, 0.0, 1},
                                          {2.0, 1.0, 1}}) {
        CAPTURE(factor, offset, invert);
        DATA_BLOCK db = make_data<T>(type, values);
        ACTION action = data_calibration(factor, offset);
        action.calibration.invert = invert;
        CHECK(apply(db, action) != 0);
        CHECK(data_of<T>(db) == values);
        CHECK(error_text().find("get_uncal") != std::string::npos);
        release(db);
        for (int method = -1; method <= 4; method++) {
            CAPTURE(method);
            db = make_dimension<T>(type, method, 10, 2, 4);
            DimensionCalibration calibration(factor, offset);
            calibration.dimension.dimcalibration.invert = invert;
            CHECK(apply(db, calibration.action) != 0);
            CHECK(error_text().find("get_uncal") != std::string::npos);
            CHECK(take_dimension<T>(db) == std::vector<T>{10, 12, 14, 16});
        }
    }
}

} // namespace

TEST_CASE("a calibration with a fraction, or that inverts, is refused for integer values", "[applyXML]")
{
    closeUdaError();
    check_fraction_refused<signed char>(UDA_TYPE_CHAR);
    check_fraction_refused<short>(UDA_TYPE_SHORT);
    check_fraction_refused<int>(UDA_TYPE_INT);
    check_fraction_refused<long>(UDA_TYPE_LONG);
    check_fraction_refused<int64_t>(UDA_TYPE_LONG64);
    check_fraction_refused<unsigned char>(UDA_TYPE_UNSIGNED_CHAR);
    check_fraction_refused<unsigned short>(UDA_TYPE_UNSIGNED_SHORT);
    check_fraction_refused<unsigned int>(UDA_TYPE_UNSIGNED_INT);
    check_fraction_refused<unsigned long>(UDA_TYPE_UNSIGNED_LONG);
    check_fraction_refused<uint64_t>(UDA_TYPE_UNSIGNED_LONG64);
}

TEST_CASE("integer data with no points are not refused", "[applyXML]")
{
    closeUdaError();
    ACTION offset = time_offset(0.5);
    ACTION axis = time_offset(0.5);
    axis.timeoffset.method = 1;
    axis.timeoffset.interval = 0.25;
    ACTION data = data_calibration(0.5, 0.0, "all");
    data.calibration.invert = 1;
    DimensionCalibration dimension(0.5, 0.25);
    for (bool allocated : {false, true}) {
        for (bool compressed : {false, true}) {
            for (ACTION* action : {&offset, &axis, &data, &dimension.action}) {
                CAPTURE(allocated, compressed, action->actionType);
                DATA_BLOCK db = make_data<int>(UDA_TYPE_INT, {1});
                db.data_n = 0;
                db.dims[0].data_type = UDA_TYPE_INT;
                db.dims[0].dim_n = 0;
                db.dims[0].compressed = compressed;
                if (!allocated) {
                    free(db.data);
                    db.data = nullptr;
                } else if (!compressed) {
                    db.dims[0].dim = static_cast<char*>(malloc(sizeof(int)));
                }
                CHECK(apply(db, *action) == 0);
                free(db.dims[0].dim);
                release(db);
            }
        }
    }
    CHECK(errors_reported() == 0);
}

TEST_CASE("a refused calibration is reported with every digit of its numbers", "[applyXML]")
{
    closeUdaError();
    DATA_BLOCK db = make_data<int>(UDA_TYPE_INT, {1, 2});
    ACTION action = data_calibration(1.0000000001, 123456789.0);
    CHECK(apply(db, action) != 0);
    const std::string text = error_text();
    CHECK(text.find("(factor 1.0000000001") != std::string::npos);
    CHECK(text.find("offset 123456789)") != std::string::npos);
    release(db);
}

TEST_CASE("a calibration with a fraction is applied to floating point data", "[applyXML]")
{
    closeUdaError();
    DATA_BLOCK db = make_data<double>(UDA_TYPE_DOUBLE, {1, 2, 3, 100});
    ACTION action = data_calibration(0.5, 0.25, "all");
    CHECK(apply(db, action) == 0);
    CHECK(data_of<double>(db) == std::vector<double>{0.75, 1.25, 1.75, 50.25});
    CHECK(errors_reported() == 0);
    release(db);
}

TEST_CASE("a calibration that is not applied is not refused", "[applyXML]")
{
    // No target, or a target that these data do not have: as before, nothing happens
    closeUdaError();
    for (const char* target : {"", "error", "aserror"}) {
        CAPTURE(target);
        DATA_BLOCK db = make_data<int>(UDA_TYPE_INT, {1, 2});
        ACTION action = data_calibration(0.5, 0.0, target);
        CHECK(apply(db, action) == 0);
        CHECK(data_of<int>(db) == std::vector<int>{1, 2});
        release(db);
    }
    CHECK(errors_reported() == 0);
}

namespace {

template <typename T>
void check_whole_calibration(int type)
{
    CAPTURE(type);
    constexpr T low = std::numeric_limits<T>::min();
    constexpr T high = std::numeric_limits<T>::max();

    // Results up to the limits of the type are exact
    DATA_BLOCK db = make_data<T>(type, {1, 2, 3, 100});
    ACTION down = data_calibration(1.0, -1.0);
    CHECK(apply(db, down) == 0);
    CHECK(data_of<T>(db) == std::vector<T>{0, 1, 2, 99});
    release(db);
    db = make_data<T>(type, {high, 1});
    CHECK(apply(db, down) == 0);
    CHECK(data_of<T>(db) == std::vector<T>{static_cast<T>(high - 1), 0});
    release(db);
    db = make_data<T>(type, {static_cast<T>(low + 1), 5});
    CHECK(apply(db, down) == 0);
    CHECK(data_of<T>(db) == std::vector<T>{low, 4});
    release(db);
    db = make_data<T>(type, {3, 0, 7});
    ACTION mirror = data_calibration(-2.0, 20.0);
    CHECK(apply(db, mirror) == 0);
    CHECK(data_of<T>(db) == std::vector<T>{14, 20, 6});
    release(db);
    CHECK(errors_reported() == 0);

    // A result beyond them is an error
    for (auto [value, factor, offset] : {std::tuple{low, 1.0, -1.0}, {high, 1.0, 1.0}, {high, 2.0, 0.0}, {T{1}, 1e30, 0.0},
                                         {T{0}, 1.0, -1e30}, {T{0}, static_cast<double>(INFINITY), 0.0}}) {
        CAPTURE(factor, offset);
        db = make_data<T>(type, {1, value});
        ACTION action = data_calibration(factor, offset);
        CHECK(apply(db, action) != 0);
        CHECK(error_text().find("get_uncal") != std::string::npos);
        release(db);
    }

    // The same rules hold for a time offset, whatever the form of the dimension
    for (int method = -1; method <= 4; method++) {
        CAPTURE(method);
        ACTION earlier = time_offset(-3.0);
        db = make_dimension<T>(type, method, 10, 2, 4);
        CHECK(apply(db, earlier) == 0);
        CHECK(take_dimension<T>(db) == std::vector<T>{7, 9, 11, 13});
        ACTION far = time_offset(-1e30);
        db = make_dimension<T>(type, method, 10, 2, 4);
        CHECK(apply(db, far) != 0);
        CHECK(error_text().find("get_notoff") != std::string::npos);
        take_dimension<T>(db);
        DimensionCalibration too_large(1e30, 0.0);
        db = make_dimension<T>(type, method, 10, 2, 4);
        CHECK(apply(db, too_large.action) != 0);
        CHECK(error_text().find("get_uncal") != std::string::npos);
        take_dimension<T>(db);
    }
}

} // namespace

TEST_CASE("a calibration of integer values in whole numbers is exact or an error", "[applyXML]")
{
    closeUdaError();
    check_whole_calibration<signed char>(UDA_TYPE_CHAR);
    check_whole_calibration<short>(UDA_TYPE_SHORT);
    check_whole_calibration<int>(UDA_TYPE_INT);
    check_whole_calibration<long>(UDA_TYPE_LONG);
    check_whole_calibration<int64_t>(UDA_TYPE_LONG64);
    check_whole_calibration<unsigned char>(UDA_TYPE_UNSIGNED_CHAR);
    check_whole_calibration<unsigned short>(UDA_TYPE_UNSIGNED_SHORT);
    check_whole_calibration<unsigned int>(UDA_TYPE_UNSIGNED_INT);
    check_whole_calibration<unsigned long>(UDA_TYPE_UNSIGNED_LONG);
    check_whole_calibration<uint64_t>(UDA_TYPE_UNSIGNED_LONG64);
}
