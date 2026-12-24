/*---------------------------------------------------------------------------------------------
* Apply Actionable XML based Corrections to Data
*
* Returns:
*
* Notes: Actions defined within the SIGNAL record have a Higher priority than
*     Actions defined within the SIGNAL_DESC record.
*
*        Priorities are subject to exp_number and pass range checks
*
*     A specific time_offset correction occurs befor any time dimension rescaling.
*
*-----------------------------------------------------------------------------------------------*/

#include "applyXML.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory.h>
#include <sstream>
#include <vector>

#include <logging/logging.h>
#include <clientserver/compressDimInternal.h>
#include <clientserver/errorLog.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaTypes.h>
#include <clientserver/stringUtils.h>

int serverParseSignalXML(DATA_SOURCE data_source, SIGNAL signal, SIGNAL_DESC signal_desc,
                         ACTIONS* actions_desc, ACTIONS* actions_sig)
{

// return -1 if No Qualifying Actionable XML otherwise return 0

    int ndesc, rc = 0;

    UDA_LOG(UDA_LOG_DEBUG, "Parsing XML\n");

//----------------------------------------------------------------------
// Anything to Parse?

    if (strlen(signal.xml) == 0 && strlen(signal_desc.xml) == 0) return -1;    // No XML to parse or switched off!

//----------------------------------------------------------------------
// Initialise

    initActions(actions_desc);        // Array of actions from the Signal_Desc record
    initActions(actions_sig);        // Array of actions from the Signal Record

//----------------------------------------------------------------------
// Parse Signal XML

    if (strlen(signal.xml) >
        0) {                    // If this Signal level XML exists then populated components takes priority.
        if ((rc = parseDoc(signal.xml, actions_sig)) != 0) {
            return 1;
        }
        UDA_LOG(UDA_LOG_DEBUG, "XML from the Signal Record parsed\n");
        printActions(*actions_sig);
    }

//----------------------------------------------------------------------
// Parse Signal_Desc XML

    if (strlen(signal_desc.xml) > 0) {
        if ((rc = parseDoc(signal_desc.xml, actions_desc)) != 0) {
            return 1;
        }

        UDA_LOG(UDA_LOG_DEBUG, "XML from the Signal_Desc Record parsed\n");
        printActions(*actions_desc);
    }

//----------------------------------------------------------------------------------------------
// Test Range Groups (Only Applies to XML from Signal_desc records)

    for (int i = 0; i < actions_sig->nactions; i++)actions_sig->action[i].inRange = 1;    // Always in Range

    ndesc = 0;
    for (int i = 0; i < actions_desc->nactions; i++) {
        UDA_LOG(UDA_LOG_DEBUG, "Range Test on Record %d\n", i);

        UDA_LOG(UDA_LOG_DEBUG, "#1 %d\n", (actions_desc->action[i].exp_range[0] == 0 ||
                                           (actions_desc->action[i].exp_range[0] > 0 &&
                                            actions_desc->action[i].exp_range[0] <= data_source.exp_number)));

        UDA_LOG(UDA_LOG_DEBUG, "#2 %d\n", (actions_desc->action[i].exp_range[1] == 0 ||
                                           (actions_desc->action[i].exp_range[1] > 0 &&
                                            actions_desc->action[i].exp_range[1] >= data_source.exp_number)));

        UDA_LOG(UDA_LOG_DEBUG, "#3 %d\n", (data_source.pass = -1 ||
                                                              ((actions_desc->action[i].pass_range[0] == -1 ||
                                                                (actions_desc->action[i].pass_range[0] > -1 &&
                                                                 actions_desc->action[i].pass_range[0] <=
                                                                 data_source.pass)) &&
                                                               (actions_desc->action[i].pass_range[1] == -1 ||
                                                                (actions_desc->action[i].pass_range[1] > -1 &&
                                                                 actions_desc->action[i].pass_range[1] >=
                                                                 data_source.pass)))));

        if ((actions_desc->action[i].exp_range[0] == 0 ||
             (actions_desc->action[i].exp_range[0] > 0 &&
              actions_desc->action[i].exp_range[0] <= data_source.exp_number)) &&
            (actions_desc->action[i].exp_range[1] == 0 ||
             (actions_desc->action[i].exp_range[1] > 0 &&
              actions_desc->action[i].exp_range[1] >= data_source.exp_number)) &&
            (data_source.pass == -1 ||
                                ((actions_desc->action[i].pass_range[0] == -1 ||
                                  (actions_desc->action[i].pass_range[0] > -1 &&
                                   actions_desc->action[i].pass_range[0] <= data_source.pass)) &&
                                 (actions_desc->action[i].pass_range[1] == -1 ||
                                  (actions_desc->action[i].pass_range[1] > -1 &&
                                   actions_desc->action[i].pass_range[1] >= data_source.pass))))) {
            ndesc++;
            actions_desc->action[i].inRange = 1;
        } else {
            actions_desc->action[i].inRange = 0;
        }
    }

    printActions(*actions_desc);

    if (actions_sig->nactions == 0 && ndesc == 0) {        // No qualifying XML from either source
        UDA_LOG(UDA_LOG_DEBUG, "No Applicable Actionable XML Found\n");
        return -1;
    }

    return 0;
}


void applyCalibration(int type, int ndata, double factor, double offset, int invert, char* array)
{
    float* fp;
    double* dp;
    char* cp;
    short* sp;
    int* ip;
    long* lp;
    long long* llp;
    unsigned char* uc;
    unsigned short* us;
    unsigned int* up;
    unsigned long* ul;
    unsigned long long* ull;

    if (array == nullptr) return;                                // No Data
    if (factor == (double)1.0E0 && offset == (double)0.0E0 && !invert) return;        // Nothing to be applied


    if (factor != (double)1.0E0 || offset != (double)0.0E0) {
        switch (type) {

            case UDA_TYPE_FLOAT:
                fp = (float*)array;
                for (int i = 0; i < ndata; i++) fp[i] = (float)factor * fp[i] + (float)offset;
                break;

            case UDA_TYPE_DOUBLE:
                dp = (double*)array;
                for (int i = 0; i < ndata; i++) dp[i] = factor * dp[i] + offset;
                break;

            case UDA_TYPE_CHAR:
                cp = (char*)array;
                for (int i = 0; i < ndata; i++) cp[i] = (char)factor * cp[i] + (char)offset;
                break;

            case UDA_TYPE_SHORT:
                sp = (short*)array;
                for (int i = 0; i < ndata; i++) sp[i] = (short)factor * sp[i] + (short)offset;
                break;

            case UDA_TYPE_INT:
                ip = (int*)array;
                for (int i = 0; i < ndata; i++) ip[i] = (int)factor * ip[i] + (int)offset;
                break;

            case UDA_TYPE_LONG:
                lp = (long*)array;
                for (int i = 0; i < ndata; i++) lp[i] = (long)factor * lp[i] + (long)offset;
                break;

// cause a bug: unresolved __fixunsdfdi  - need gcc_s library
            case UDA_TYPE_LONG64:
                llp = (long long*)array;
                for (int i = 0; i < ndata; i++) llp[i] = (long long)factor * llp[i] + (long long)offset;
                break;

            case UDA_TYPE_UNSIGNED_CHAR:
                uc = (unsigned char*)array;
                for (int i = 0; i < ndata; i++) uc[i] = (unsigned char)factor * uc[i] + (unsigned char)offset;
                break;

            case UDA_TYPE_UNSIGNED_SHORT:
                us = (unsigned short*)array;
                for (int i = 0; i < ndata; i++) us[i] = (unsigned short)factor * us[i] + (unsigned short)offset;
                break;

            case UDA_TYPE_UNSIGNED_INT:
                up = (unsigned int*)array;
                for (int i = 0; i < ndata; i++) up[i] = (unsigned int)factor * up[i] + (unsigned int)offset;
                break;

            case UDA_TYPE_UNSIGNED_LONG:
                ul = (unsigned long*)array;
                for (int i = 0; i < ndata; i++) ul[i] = (unsigned long)factor * ul[i] + (unsigned long)offset;
                break;

            case UDA_TYPE_UNSIGNED_LONG64:
                ull = (unsigned long long*)array;
                for (int i = 0; i < ndata; i++) ull[i] = (unsigned long long)factor * ull[i] +
                                                         (unsigned long long)offset;
                break;

            default:
                break;
        }
    }

    // Invert floating point number: Integers would all be zero!

    if (invert) {
        switch (type) {

            case UDA_TYPE_FLOAT:
                fp = (float*)array;
                for (int i = 0; i < ndata; i++)
                    if (fp[i] != 0.0) { fp[i] = 1.0f / fp[i]; }
                    else { fp[i] = NAN; }
                break;

            case UDA_TYPE_DOUBLE:
                dp = (double*)array;
                for (int i = 0; i < ndata; i++)
                    if (dp[i] != 0.0) { dp[i] = 1.0 / dp[i]; }
                    else { dp[i] = NAN; }
                break;

            default:
                break;
        }
    }
}


// Add a time offset to an array of 64-bit integers, exactly or not at all: a double cannot hold every such value. The
// fraction of the offset is dropped, as it is for the other integer types.
template <typename T>
static int offsetInteger64(char* array, int ndata, double offset)
{
    if (array == nullptr) return 0;

    T* values = (T*)array;
    const double magnitude = std::trunc(std::fabs(offset));
    bool fits = magnitude < 18446744073709551616.0;                // 2^64 (false for NaN)
    const uint64_t shift = fits ? (uint64_t)magnitude : 0;
    for (int i = 0; fits && i < ndata; i++) {
        // The distance to the limit of the type, and the sum, are exact in unsigned arithmetic
        const uint64_t value = (uint64_t)values[i];
        if (offset < 0.0) {
            fits = shift <= value - (uint64_t)std::numeric_limits<T>::min();
            if (fits) values[i] = (T)(value - shift);
        } else {
            fits = shift <= (uint64_t)std::numeric_limits<T>::max() - value;
            if (fits) values[i] = (T)(value + shift);
        }
    }
    if (!fits) {
        UDA_THROW_ERROR(999, "The time offset takes a 64-bit integer time dimension beyond the range of its type");
    }
    return 0;
}

static bool isInteger(int type)
{
    switch (type) {
        case UDA_TYPE_CHAR:
        case UDA_TYPE_SHORT:
        case UDA_TYPE_INT:
        case UDA_TYPE_LONG:
        case UDA_TYPE_LONG64:
        case UDA_TYPE_UNSIGNED_CHAR:
        case UDA_TYPE_UNSIGNED_SHORT:
        case UDA_TYPE_UNSIGNED_INT:
        case UDA_TYPE_UNSIGNED_LONG:
        case UDA_TYPE_UNSIGNED_LONG64:
            return true;
        default:
            return false;
    }
}

// Replace the model of a compressed dimension by its values
static int expandModel(DIMS* dim)
{
    if (int err = expandDim(dim)) {
        UDA_THROW_ERROR(err, "Invalid compressed dimension model supplied by the data source");
    }
    return 0;
}

// Correct a compressed dimension (factor * x + offset) by changing the origins and steps of its model, if that gives
// exactly the values that correcting the array gives. For floating point types it may not: each value would be rounded
// differently. Returns false, with the dimension unchanged, if its values have to be corrected instead.
static bool correctModel(DIMS* dim, double factor, double offset)
{
    const bool domains = dim->method == 1 || dim->method == 3;
    if (dim->dim_n <= 0 || dim->method == 2 || validateDim(dim) != 0) {
        return false;
    }

    DIMS corrected = *dim;
    std::vector<char> origins;
    std::vector<char> steps;
    if (domains) {
        const size_t elements = dim->method == 3 ? 1 : dim->udoms;      // a method 3 model has one origin and one step
        const size_t bytes = elements * getSizeOf((UDA_TYPE)dim->data_type);
        origins.assign(dim->offs, dim->offs + bytes);
        steps.assign(dim->ints, dim->ints + bytes);
        applyCalibration(dim->data_type, (int)elements, factor, offset, 0, origins.data());
        applyCalibration(dim->data_type, (int)elements, factor, 0.0, 0, steps.data());
        corrected.offs = origins.data();
        corrected.ints = steps.data();
    } else if (dim->data_type == UDA_TYPE_FLOAT) {
        float origin = (float)dim->dim0;
        float step = (float)dim->diff;
        applyCalibration(UDA_TYPE_FLOAT, 1, factor, offset, 0, (char*)&origin);
        applyCalibration(UDA_TYPE_FLOAT, 1, factor, 0.0, 0, (char*)&step);
        corrected.dim0 = origin;
        corrected.diff = step;
    } else {
        applyCalibration(UDA_TYPE_DOUBLE, 1, factor, offset, 0, (char*)&corrected.dim0);
        applyCalibration(UDA_TYPE_DOUBLE, 1, factor, 0.0, 0, (char*)&corrected.diff);
    }

    const bool exact = correctedModelIsExact(dim, &corrected, [&](char* values, int n) {
        applyCalibration(dim->data_type, n, factor, offset, 0, values);
        return true;
    });
    if (exact) {
        dim->dim0 = corrected.dim0;
        dim->diff = corrected.diff;
        std::copy(origins.begin(), origins.end(), dim->offs);
        std::copy(steps.begin(), steps.end(), dim->ints);
    }
    return exact;
}

// Integer values cannot hold the result of a factor or an offset with a fraction, and keep their type
static int checkCalibration(int type, double factor, double offset, const char* what)
{
    if (isInteger(type) && !(factor == std::trunc(factor) && offset == std::trunc(offset))) {
        std::ostringstream msg;
        msg << "The calibration of the " << what << " (factor " << factor << ", offset " << offset
            << ") is not in whole numbers, but the values are integers. To read them without calibration, set the client"
               " property get_uncal";
        UDA_THROW_ERROR(999, msg.str().c_str());
    }
    return 0;
}

static int calibrateArray(int type, int ndata, double factor, double offset, int invert, char* array, const char* what)
{
    if (array == nullptr) {
        return 0;
    }
    if (int err = checkCalibration(type, factor, offset, what)) {
        return err;
    }
    applyCalibration(type, ndata, factor, offset, invert, array);
    return 0;
}

// Calibrate the values of a dimension: a compressed one gives the same values as the same dimension sent as an array
static int calibrateDim(DIMS* dim, const DIMCALIBRATION& cal)
{
    if (dim->compressed) {
        if (int err = checkCalibration(dim->data_type, cal.factor, cal.offset, "dimension")) {
            return err;
        }
        if (!cal.invert && correctModel(dim, cal.factor, cal.offset)) {
            return 0;
        }
        if (int err = expandModel(dim)) {
            return err;
        }
    }
    return calibrateArray(dim->data_type, dim->dim_n, cal.factor, cal.offset, cal.invert, dim->dim, "dimension");
}

// Add a time offset to an integer dimension. The fraction of the offset is dropped, whatever the form of the dimension.
static int offsetIntegerDim(DIMS* dim, double offset)
{
    const double whole = std::trunc(offset);
    if (dim->compressed) {
        if (correctModel(dim, 1.0, whole)) {
            return 0;
        }
        if (int err = expandModel(dim)) {
            return err;
        }
    }
    switch (dim->data_type) {
        case UDA_TYPE_LONG64:
            return offsetInteger64<int64_t>(dim->dim, dim->dim_n, whole);
        case UDA_TYPE_UNSIGNED_LONG64:
            return offsetInteger64<uint64_t>(dim->dim, dim->dim_n, whole);
        default:
            applyCalibration(dim->data_type, dim->dim_n, 1.0, whole, 0, dim->dim);
            return 0;
    }
}

int serverApplySignalXML(CLIENT_BLOCK client_block, DATA_SOURCE* data_source, SIGNAL* signal,
                          SIGNAL_DESC* signal_desc,
                          DATA_BLOCK* data_block, ACTIONS actions)
{

    int ndata, dimid;

    float* fp;
    double* dp;

    UDA_LOG(UDA_LOG_DEBUG, "Applying XML\n");

    if (client_block.get_asis) return 0;            // User specifies No Actions to be Applied

    //----------------------------------------------------------------------------------------------
    // Loop over all actions

    for (int i = 0; i < actions.nactions; i++) {

        if (!actions.action[i].inRange) continue;        // Out of Pulse/Pass Range

        switch (actions.action[i].actionType) {

            //----------------------------------------------------------------------------------------------
            // Documentation Changes: Label/Units Corrections

            case UDA_DOCUMENTATION_TYPE:
                if (strlen(actions.action[i].documentation.label) > 0)
                    strcpy(data_block->data_label, actions.action[i].documentation.label);

                if (strlen(actions.action[i].documentation.units) > 0)
                    strcpy(data_block->data_units, actions.action[i].documentation.units);

                if (strlen(actions.action[i].documentation.description) > 0)
                    strcpy(data_block->data_desc, actions.action[i].documentation.description);

                for (int j = 0; j < actions.action[i].documentation.ndimensions; j++) {
                    if (actions.action[i].documentation.dimensions[j].dimType == UDA_DIM_DOCUMENTATION_TYPE) {
                        if (actions.action[i].documentation.dimensions[j].dimid > -1 &&
                            (unsigned int)actions.action[i].documentation.dimensions[j].dimid < data_block->rank) {
                            if (strlen(actions.action[i].documentation.dimensions[j].dimdocumentation.label) > 0)
                                strcpy(data_block->dims[actions.action[i].documentation.dimensions[j].dimid].dim_label,
                                       actions.action[i].documentation.dimensions[j].dimdocumentation.label);
                            if (strlen(actions.action[i].documentation.dimensions[j].dimdocumentation.units) > 0)
                                strcpy(data_block->dims[actions.action[i].documentation.dimensions[j].dimid].dim_units,
                                       actions.action[i].documentation.dimensions[j].dimdocumentation.units);
                        }
                    }
                }
                break;

                //----------------------------------------------------------------------------------------------
                // Error Models (Asymmetry is decided by the model's properties, not by the XML)

            case UDA_ERROR_MODEL_TYPE:
                data_block->error_model = actions.action[i].errormodel.model;
                data_block->error_param_n = actions.action[i].errormodel.param_n;
                for (int j = 0; j < data_block->error_param_n; j++)
                    data_block->errparams[j] = actions.action[i].errormodel.params[j];

                for (int j = 0; j < actions.action[i].errormodel.ndimensions; j++) {
                    if (actions.action[i].errormodel.dimensions[j].dimType == UDA_DIM_ERROR_MODEL_TYPE) {
                        if (actions.action[i].errormodel.dimensions[j].dimid > -1 &&
                            (unsigned int)actions.action[i].errormodel.dimensions[j].dimid < data_block->rank) {
                            data_block->dims[actions.action[i].errormodel.dimensions[j].dimid].error_model =
                                    actions.action[i].errormodel.dimensions[j].dimerrormodel.model;
                            data_block->dims[actions.action[i].errormodel.dimensions[j].dimid].error_param_n =
                                    actions.action[i].errormodel.dimensions[j].dimerrormodel.param_n;
                            int jj;
                            for (jj = 0; jj < actions.action[i].errormodel.dimensions[j].dimerrormodel.param_n; jj++) {
                                data_block->dims[actions.action[i].errormodel.dimensions[j].dimid].errparams[jj] =
                                        actions.action[i].errormodel.dimensions[j].dimerrormodel.params[jj];
                            }
                        }
                    }
                }
                break;

                //----------------------------------------------------------------------------------------------
                // Timing Offset error corrections

                // Default compression method 0 = start value + multiple offsets

                // timeoffset.method == 0 => there must be a Non_Zero offset value
                // timeoffset.method == 1 => Create a New Time Vector using both Offset and Interval values.
                // timeoffset.method == 2 => Create a New Time Vector using an interval value only. Use the Original Starting value if possible.

            case UDA_TIME_OFFSET_TYPE:

                if (client_block.get_notoff || data_block->order < 0) {
                    break;
                }

                // Create a New Time Vector

                if ((actions.action[i].timeoffset.method == 1 || actions.action[i].timeoffset.method == 2) &&
                    actions.action[i].timeoffset.interval != (double)0.0E0) {

                    // Correct the Interval Only not the Starting value: Change to the standard simple data compression model

                    if (actions.action[i].timeoffset.method == 2) {

                        if (data_block->dims[data_block->order].method == 1 &&
                            data_block->dims[data_block->order].udoms == 1
                            && data_block->dims[data_block->order].data_type == UDA_TYPE_FLOAT) {
                            float* offs = (float*)data_block->dims[data_block->order].offs;
                            data_block->dims[data_block->order].method = 0;
                            data_block->dims[data_block->order].dim0 = (double)*offs;
                            data_block->dims[data_block->order].diff = actions.action[i].timeoffset.interval;

                            if (data_block->dims[data_block->order].compressed) {        // Free Heap
                                void* cptr = nullptr;
                                if ((cptr = (void*)data_block->dims[data_block->order].sams) != nullptr) free(cptr);
                                if ((cptr = (void*)data_block->dims[data_block->order].offs) != nullptr) free(cptr);
                                if ((cptr = (void*)data_block->dims[data_block->order].ints) != nullptr) free(cptr);
                                data_block->dims[data_block->order].sams = nullptr;
                                data_block->dims[data_block->order].offs = nullptr;
                                data_block->dims[data_block->order].ints = nullptr;
                            } else {
                                if (data_block->dims[data_block->order].dim != nullptr) {
                                    free(data_block->dims[data_block->order].dim);
                                }
                                data_block->dims[data_block->order].dim = nullptr;
                            }

                            data_block->dims[data_block->order].compressed = 1;
                        }

                        break;
                    }

                    // Correct both the Starting and Interval values: Change to the standard simple data compression model

                    if (actions.action[i].timeoffset.method == 1) {

                        if (data_block->dims[data_block->order].compressed) {        // Free Heap with erroneous data
                            void* cptr = nullptr;
                            if ((cptr = (void*)data_block->dims[data_block->order].sams) != nullptr) free(cptr);
                            if ((cptr = (void*)data_block->dims[data_block->order].offs) != nullptr) free(cptr);
                            if ((cptr = (void*)data_block->dims[data_block->order].ints) != nullptr) free(cptr);
                            data_block->dims[data_block->order].sams = nullptr;
                            data_block->dims[data_block->order].offs = nullptr;
                            data_block->dims[data_block->order].ints = nullptr;
                        } else {
                            if (data_block->dims[data_block->order].dim != nullptr) {
                                free(data_block->dims[data_block->order].dim);
                            }
                            data_block->dims[data_block->order].dim = nullptr;
                        }

                        data_block->dims[data_block->order].method = 0;
                        data_block->dims[data_block->order].compressed = 1;
                        data_block->dims[data_block->order].dim0 = actions.action[i].timeoffset.offset;
                        data_block->dims[data_block->order].diff = actions.action[i].timeoffset.interval;

                        break;
                    }

                    break;
                }

                // Standard Offset Correction Only

                if (actions.action[i].timeoffset.method == 0 && actions.action[i].timeoffset.offset != (double)0.0E0) {

                    if (isInteger(data_block->dims[data_block->order].data_type)) {
                        if (int offset_err = offsetIntegerDim(&data_block->dims[data_block->order],
                                                              actions.action[i].timeoffset.offset)) {
                            return offset_err;
                        }
                        break;
                    }

                    if (data_block->dims[data_block->order].compressed) {

                        UDA_LOG(UDA_LOG_DEBUG, "Time Dimension Compressed\n");
                        UDA_LOG(UDA_LOG_DEBUG, "Order           = %d\n", data_block->order);
                        UDA_LOG(UDA_LOG_DEBUG, "Timing Offset   = %f\n", (float)actions.action[i].timeoffset.offset);
                        UDA_LOG(UDA_LOG_DEBUG, "Method          = %d\n", data_block->dims[data_block->order].method);

                        switch (data_block->dims[data_block->order].method) {

                            case 0:
                            case 4:   // linear model like method 0 (fma evaluation): the same origin shift
// ***
                                data_block->dims[data_block->order].dim0 =
                                        data_block->dims[data_block->order].dim0 + actions.action[i].timeoffset.offset;
                                break;

                            case 1:
                                switch (data_block->dims[data_block->order].data_type) {
                                    unsigned int ii;
                                    case UDA_TYPE_FLOAT:
                                        fp = (float*)data_block->dims[data_block->order].offs;
                                        for (ii = 0; ii < data_block->dims[data_block->order].udoms; ii++) {
                                            fp[ii] = fp[ii] + (float)actions.action[i].timeoffset.offset;
                                        }
                                        break;
                                    case UDA_TYPE_DOUBLE:
                                        dp = (double*)data_block->dims[data_block->order].offs;
                                        for (ii = 0; ii < data_block->dims[data_block->order].udoms; ii++) {
                                            dp[ii] = dp[ii] + actions.action[i].timeoffset.offset;
                                        }
                                        break;
                                    default:
                                        break;
                                }
                                break;

                            case 2:
                                switch (data_block->dims[data_block->order].data_type) {
                                    unsigned int ii;
                                    case UDA_TYPE_FLOAT:
                                        fp = (float*)data_block->dims[data_block->order].offs;
                                        for (ii = 0; ii < data_block->dims[data_block->order].udoms; ii++) {
                                            fp[ii] = fp[ii] + (float)actions.action[i].timeoffset.offset;
                                        }
                                        break;
                                    case UDA_TYPE_DOUBLE:
                                        dp = (double*)data_block->dims[data_block->order].offs;
                                        for (ii = 0; ii < data_block->dims[data_block->order].udoms; ii++) {
                                            dp[ii] = dp[ii] + actions.action[i].timeoffset.offset;
                                        }
                                        break;
                                    default:
                                        break;
                                }
                                break;

                            case 3:
                                switch (data_block->dims[data_block->order].data_type) {
                                    case UDA_TYPE_FLOAT:
                                        fp = (float*)data_block->dims[data_block->order].offs;
                                        fp[0] = fp[0] + (float)actions.action[i].timeoffset.offset;
                                        break;
                                    case UDA_TYPE_DOUBLE:
                                        dp = (double*)data_block->dims[data_block->order].offs;
                                        dp[0] = dp[0] + actions.action[i].timeoffset.offset;
                                        break;
                                    default:
                                        break;
                                }
                                break;

                            default:
                                break;
                        }

                    } else {

                        ndata = data_block->dims[data_block->order].dim_n;

                        UDA_LOG(UDA_LOG_DEBUG, "Dimension Not Compressed\n");
                        UDA_LOG(UDA_LOG_DEBUG, "No. Time Points = %d\n", ndata);
                        UDA_LOG(UDA_LOG_DEBUG, "Order           = %d\n", data_block->order);
                        UDA_LOG(UDA_LOG_DEBUG, "Timing Offset   = %f\n", (float)actions.action[i].timeoffset.offset);

                        switch (data_block->dims[data_block->order].data_type) {
                            int ii;
                            case UDA_TYPE_FLOAT:
                                UDA_LOG(UDA_LOG_DEBUG, "Correcting Time Dimension\n");
                                UDA_LOG(UDA_LOG_DEBUG, "Offset ? : %f\n", (float)actions.action[i].timeoffset.offset);
                                fp = (float*)data_block->dims[data_block->order].dim;
                                for (ii = 0; ii < ndata; ii++) {
                                    fp[ii] = (float)actions.action[i].timeoffset.offset + fp[ii];
                                }
                                break;
                            case UDA_TYPE_DOUBLE:
                                dp = (double*)data_block->dims[data_block->order].dim;
                                for (ii = 0; ii < ndata; ii++) {
                                    dp[ii] = actions.action[i].timeoffset.offset + dp[ii];
                                }
                                break;
                            default:
                                break;
                        }
                    }
                }
                break;

                //----------------------------------------------------------------------------------------------
                // Calibration Corrections

            case UDA_CALIBRATION_TYPE:

                if (!client_block.get_uncal) {

                    // Data Corrections

                    if (STR_EQUALS("data", actions.action[i].calibration.target) ||
                        STR_EQUALS("all", actions.action[i].calibration.target)) {

                        if (strlen(actions.action[i].calibration.units) > 0)
                            strcpy(data_block->data_units, actions.action[i].calibration.units);

                        if (int cal_err = calibrateArray(data_block->data_type, data_block->data_n,
                                                         actions.action[i].calibration.factor,
                                                         actions.action[i].calibration.offset,
                                                         actions.action[i].calibration.invert,
                                                         data_block->data, "data")) {
                            return cal_err;
                        }
                    }

                    if (STR_EQUALS("error", actions.action[i].calibration.target) ||
                        STR_EQUALS("all", actions.action[i].calibration.target)) {
                        if (int cal_err = calibrateArray(data_block->error_type, data_block->data_n,
                                                         actions.action[i].calibration.factor,
                                                         actions.action[i].calibration.offset,
                                                         actions.action[i].calibration.invert,
                                                         data_block->errhi, "errors of the data")) {
                            return cal_err;
                        }
                    }

                    if (STR_EQUALS("aserror", actions.action[i].calibration.target) ||
                        STR_EQUALS("all", actions.action[i].calibration.target)) {
                        if (int cal_err = calibrateArray(data_block->error_type, data_block->data_n,
                                                         actions.action[i].calibration.factor,
                                                         actions.action[i].calibration.offset,
                                                         actions.action[i].calibration.invert,
                                                         data_block->errlo, "asymmetric errors of the data")) {
                            return cal_err;
                        }
                    }

                    // Dimension Corrections

                    for (int j = 0; j < actions.action[i].calibration.ndimensions; j++) {

                        dimid = actions.action[i].calibration.dimensions[j].dimid;

                        if (actions.action[i].calibration.dimensions[j].dimType == UDA_DIM_CALIBRATION_TYPE &&
                            actions.action[i].actionId != 0 && dimid > -1 && (unsigned int)dimid < data_block->rank) {

                            if (strlen(actions.action[i].calibration.dimensions[j].dimcalibration.units) > 0)
                                strcpy(data_block->dims[dimid].dim_units,
                                       actions.action[i].calibration.dimensions[j].dimcalibration.units);

                            if (actions.action[i].calibration.dimensions[j].dimcalibration.factor != (double)1.0E0 ||
                                actions.action[i].calibration.dimensions[j].dimcalibration.offset != (double)0.0E0) {

                                if (STR_EQUALS("data", actions.action[i].calibration.target) ||
                                    STR_EQUALS("all", actions.action[i].calibration.target)) {
                                    if (int cal_err = calibrateDim(&data_block->dims[dimid],
                                                                   actions.action[i].calibration.dimensions[j].dimcalibration)) {
                                        return cal_err;
                                    }
                                }

                                if (STR_EQUALS("error", actions.action[i].calibration.target) ||
                                    STR_EQUALS("all", actions.action[i].calibration.target)) {
                                    if (int cal_err = calibrateArray(data_block->dims[dimid].error_type, data_block->dims[dimid].dim_n,
                                                                     actions.action[i].calibration.dimensions[j].dimcalibration.factor,
                                                                     actions.action[i].calibration.dimensions[j].dimcalibration.offset,
                                                                     actions.action[i].calibration.dimensions[j].dimcalibration.invert,
                                                                     data_block->dims[dimid].errhi, "errors of the dimension")) {
                                        return cal_err;
                                    }
                                }

                                if (STR_EQUALS("aserror", actions.action[i].calibration.target) ||
                                    STR_EQUALS("all", actions.action[i].calibration.target)) {
                                    if (int cal_err = calibrateArray(data_block->dims[dimid].error_type, data_block->dims[dimid].dim_n,
                                                                     actions.action[i].calibration.dimensions[j].dimcalibration.factor,
                                                                     actions.action[i].calibration.dimensions[j].dimcalibration.offset,
                                                                     actions.action[i].calibration.dimensions[j].dimcalibration.invert,
                                                                     data_block->dims[dimid].errlo, "asymmetric errors of the dimension")) {
                                        return cal_err;
                                    }
                                }

                            }
                        }
                    }
                }
                break;

            default:
                break;
        }

    }

    return 0;
}



// Combine the set of Actions from both sources with Signal XML having Priority of Signal_Desc XML

void serverDeselectSignalXML(ACTIONS* actions_desc, ACTIONS* actions_sig)
{

    int type;

    UDA_LOG(UDA_LOG_DEBUG, "Deselecting Conflicting XML\n");

//----------------------------------------------------------------------------------------------
// Loop over all Signal actions

    for (int i = 0; i < actions_sig->nactions; i++) {

        type = actions_sig->action[i].actionType;        // Target (This has Priority)

// Loop over all Signal_Desc actions

        for (int j = 0; j < actions_desc->nactions; j++) {
            if (!actions_desc->action[j].inRange) continue;                        // Out of Pulse/Pass Range
            if (actions_desc->action[j].actionType == type) actions_desc->action[j].inRange = 0;    // Disable
        }
    }
}
