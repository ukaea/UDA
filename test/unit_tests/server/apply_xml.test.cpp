// Time offset and dimension calibration corrections on a dimension that is already compressed (a plugin supplied
// model): method 4 (fma linear) is the same linear model as method 0, so it must be corrected the same way.
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

#include <clientserver/compressDimInternal.h>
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

void apply(DATA_BLOCK& db, ACTION& action)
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
    serverApplySignalXML(client_block, &data_source, &signal, &signal_desc, &db, actions);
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
