// Time offset and dimension calibration corrections on a dimension that is already compressed (a plugin supplied
// model): method 4 (fma linear) is the same linear model as method 0, so it must be corrected the same way.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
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
        snprintf(action.calibration.target, sizeof(action.calibration.target), "data");
        action.calibration.ndimensions = 1;
        action.calibration.dimensions = &dimension;
        apply(db, action);
        CHECK(db.dims[0].diff == 6.0);
        CHECK(db.dims[0].dim0 == 1.5);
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
        for (double offset : {5.0, -3.0, 2.75, -2.75}) {        // a fraction is dropped, as for the other integer types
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
