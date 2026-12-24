/*---------------------------------------------------------------
* IDAM Model Based Symmetric/Asymmetric Error Data Generation
*
* Input Arguments:
* Returns:
*
*
*
* Notes:
*
*--------------------------------------------------------------*/

#include "generateErrors.h"

#include <math.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>

#include <clientserver/udaErrors.h>
#include <clientserver/udaTypes.h>
#include <clientserver/errorLog.h>
#include <clientserver/allocData.h>

#include "accAPI.h"

#ifndef NO_GSL_LIB
#  include <gsl/gsl_randist.h>
#endif

//--------------------------------------------------------------------------------------------------------------
// Generate Error Data

int idamErrorModel(int model, int param_n, float* params, int data_n, float* data, int* asymmetry, float* errhi,
                   float* errlo)
{
    *asymmetry = 0;        // No Error Asymmetry for most models

    switch (model) {

        case ERROR_MODEL_DEFAULT:
            if (param_n != 2) return 1;
            for (int i = 0; i < data_n; i++) {
                errhi[i] = params[0] + params[1] * fabsf(data[i]);
                errlo[i] = errhi[i];
            }
            break;

        case ERROR_MODEL_DEFAULT_ASYMMETRIC:
            if (param_n != 4) return 1;
            *asymmetry = 1;
            for (int i = 0; i < data_n; i++) {
                errhi[i] = params[0] + params[1] * fabsf(data[i]);
                errlo[i] = params[2] + params[3] * fabsf(data[i]);
            }
            break;

        default:
            for (int i = 0; i < data_n; i++) {
                errhi[i] = 0.0;
                errlo[i] = 0.0;
            }
    }

    return 0;
}

//--------------------------------------------------------------------------------------------------------------
// Generate Synthetic Data using Random Number generators * PDFs
//
// NB: to change the default GSL library settings use the following environment variables
//    GSL_RNG_SEED    12345        for the seed value
//    GSL_RNG_TYPE    mrg        for the name of the random number generator

int idamSyntheticModel(int model, int param_n, float* params, int data_n, float* data)
{

#ifdef NO_GSL_LIB
    int err = 999;
    addIdamError(UDA_CODE_ERROR_TYPE, "idamSyntheticModel", err,
                 "Random Number Generators from the GSL library required.");
    return 999;
#else
    float shift;
    static gsl_rng *random=nullptr;

    if(random == nullptr) {        // Initialise the Random Number System
        gsl_rng_env_setup();
        random = gsl_rng_alloc (gsl_rng_default);
        gsl_rng_set(random, (unsigned long int) ERROR_MODEL_SEED);    // Seed the Random Number generator with the library default
    }

    switch (model) {

    case ERROR_MODEL_GAUSSIAN:      // Standard normal Distribution
        if(param_n < 1 || param_n > 2) return 1;
        if(param_n == 2) gsl_rng_set(random, (unsigned long int) params[1]);        // Change the Seed before Sampling
        for(i=0; i<data_n; i++) data[i] = data[i] + (float) gsl_ran_gaussian (random, (double) params[0]); // Random sample from PDF
        break;

    case ERROR_MODEL_RESEED:                              // Change the Seed
        if(param_n == 1) gsl_rng_set(random, (unsigned long int) params[0]);
        break;

    case ERROR_MODEL_GAUSSIAN_SHIFT:
        if(param_n < 1 || param_n > 2) return 1;
        if(param_n == 2) gsl_rng_set(random, (unsigned long int) params[1]);        // Change the Seed before Sampling
        shift = (float) gsl_ran_gaussian (random, (double) params[0]);
        for(i=0; i<data_n; i++) data[i] = data[i] + shift;                // Random linear shift of data array
        break;

    case ERROR_MODEL_POISSON:
        if(param_n < 0 || param_n > 1) return 1;
        if(param_n == 1) gsl_rng_set(random, (unsigned long int) params[0]);                // Change the Seed before Sampling
        for(i=0; i<data_n; i++) data[i] = data[i] + (float) gsl_ran_poisson(random, (double)data[i]);    // Randomly perturb data array
        break;
    }

    return 0;
#endif
}

//--------------------------------------------------------------------------------------------------------------
// Conversion between the typed arrays of a data block and the float arrays the models work on

namespace {

using FloatArray = std::unique_ptr<float[]>;

FloatArray newFloatArray(int count)
{
    return FloatArray(new (std::nothrow) float[count]);
}

// Call function with a value of the C++ type of a (real) numeric type code. False if the code is not one.
template <typename Function>
bool withNumericType(int type, Function&& function)
{
    switch (type) {
        case UDA_TYPE_FLOAT: function(float{}); return true;
        case UDA_TYPE_DOUBLE: function(double{}); return true;
        case UDA_TYPE_CHAR: function((signed char)0); return true;    // plain char is unsigned on some platforms
        case UDA_TYPE_SHORT: function(short{}); return true;
        case UDA_TYPE_INT: function(int{}); return true;
        case UDA_TYPE_LONG: function(long{}); return true;
        case UDA_TYPE_LONG64: function((long long int)0); return true;
        case UDA_TYPE_UNSIGNED_CHAR: function((unsigned char)0); return true;
        case UDA_TYPE_UNSIGNED_SHORT: function((unsigned short)0); return true;
        case UDA_TYPE_UNSIGNED_INT: function((unsigned int)0); return true;
        case UDA_TYPE_UNSIGNED_LONG: function((unsigned long)0); return true;
        case UDA_TYPE_UNSIGNED_LONG64: function((unsigned long long int)0); return true;
        default: return false;
    }
}

bool copyToFloat(int type, const char* values, int count, float* out)
{
    return withNumericType(type, [&](auto zero) {
        auto typed = reinterpret_cast<const decltype(zero)*>(values);
        for (int i = 0; i < count; i++) out[i] = (float)typed[i];
    });
}

// Integers are truncated, as by a cast, and limited to the range of the type (a cast of a value outside it is undefined)
template <typename T>
T fromFloat(float value)
{
    if constexpr (std::is_floating_point_v<T>) {
        return (T)value;
    } else {
        if (std::isnan(value)) return 0;
        if (value <= (float)(std::numeric_limits<T>::min)()) return (std::numeric_limits<T>::min)();
        if (value >= (float)(std::numeric_limits<T>::max)()) return (std::numeric_limits<T>::max)();
        return (T)value;
    }
}

void copyFromFloat(int type, const float* values, int count, char* out)
{
    withNumericType(type, [&](auto zero) {
        using T = decltype(zero);
        auto typed = reinterpret_cast<T*>(out);
        for (int i = 0; i < count; i++) typed[i] = fromFloat<T>(values[i]);
    });
}

//--------------------------------------------------------------------------------------------------------------
// The signal (DATA_BLOCK) and its dimensions (DIMS) name their type, model and array fields alike: the functions below
// serve both, and take everything from the block they are given.

template <typename Block>
bool hasModel(const Block& block)
{
    return block.error_model > ERROR_MODEL_UNKNOWN && block.error_model < ERROR_MODEL_UNDEFINED;
}

template <typename Block>
int modelParameterCount(const Block& block)
{
    return (std::min)(block.error_param_n, MAXERRPARAMS);
}

template <typename Block>
bool isComplex(const Block& block)
{
    return block.data_type == UDA_TYPE_DCOMPLEX || block.data_type == UDA_TYPE_COMPLEX;
}

// Make sure an error array can hold count elements of the block's data type. An existing array has elements of the
// error type, or of the data type when the error type is unknown (allocData, allocDim).
template <typename Block>
bool reserveErrorArray(const Block& block, int count, char** array)
{
    const size_t size = getSizeOf((UDA_TYPE)block.data_type);
    const int current_type = block.error_type == UDA_TYPE_UNKNOWN ? block.data_type : block.error_type;
    if (*array != nullptr && getSizeOf((UDA_TYPE)current_type) >= size) {
        return true;
    }
    auto resized = (char*)calloc(count, size);
    if (resized == nullptr) {
        return false;
    }
    free(*array);
    *array = resized;
    return true;
}

// No errors could be generated. Without errors from the server the array returned to the user has not been written to
// yet: make it zero, as it is for data without a model.
template <typename Block>
void clearUnsetErrors(Block* block, int count)
{
    const size_t size = getSizeOf((UDA_TYPE)block->data_type);
    if (block->error_type != UDA_TYPE_UNKNOWN || count <= 0 || size == 0) {
        return;
    }
    block->errasymmetry = 0;
    if (reserveErrorArray(*block, count, &block->errhi)) {
        memset(block->errhi, '\0', count * size);
    }
}

template <typename Block>
int generateModelErrors(Block* block, const char* values, int count, const char* location)
{
    if (values == nullptr || count <= 0 || !hasModel(*block)) return 0;    // No Data or no valid Model

    if (isComplex(*block)) {
        addIdamError(UDA_CODE_ERROR_TYPE, location, 999, "Not configured to Generate Complex Type Synthetic Data");
        return 999;
    }

    FloatArray data = newFloatArray(count);
    FloatArray errhi = newFloatArray(count);
    FloatArray errlo = newFloatArray(count);
    if (!data || !errhi || !errlo) return 1;

    if (!copyToFloat(block->data_type, values, count, data.get())) return 0;    // Not a numeric type

    int asymmetry = 0;
    int err = idamErrorModel(block->error_model, modelParameterCount(*block), block->errparams, count, data.get(),
                             &asymmetry, errhi.get(), errlo.get());
    if (err != 0) return err;

    // Return the Error Arrays: they have the type of the data

    if (!reserveErrorArray(*block, count, &block->errhi) ||
        (asymmetry && !reserveErrorArray(*block, count, &block->errlo))) {
        return ERROR_ALLOCATING_HEAP;
    }
    copyFromFloat(block->data_type, errhi.get(), count, block->errhi);
    if (asymmetry) {
        copyFromFloat(block->data_type, errlo.get(), count, block->errlo);
    }
    block->error_type = block->data_type;
    block->errasymmetry = asymmetry;
    return 0;
}

// values are the original data: synthetic data are made from them, not from an earlier synthetic set
template <typename Block>
int generateSynthetic(Block* block, const char* values, int count, const char* location)
{
    if (values == nullptr || count <= 0 || !hasModel(*block)) return 0;    // No Data or no valid Model

    if (isComplex(*block)) {
        addIdamError(UDA_CODE_ERROR_TYPE, location, 999, "Not configured to Generate Complex Type Synthetic Data");
        return 999;
    }

    FloatArray data = newFloatArray(count);
    if (!data) {
        addIdamError(UDA_CODE_ERROR_TYPE, location, 1, "Problem Allocating Heap Memory for Synthetic Data");
        return 1;
    }

    if (!copyToFloat(block->data_type, values, count, data.get())) return 0;    // Not a numeric type

    int err = idamSyntheticModel(block->error_model, modelParameterCount(*block), block->errparams, count, data.get());
    if (err != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, location, err, "Unable to Generate Synthetic Data");
        return err;
    }

    if (block->synthetic == nullptr &&
        (err = allocArray(block->data_type, count, &block->synthetic)) != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, location, err, "Problem Allocating Heap Memory for Synthetic Data");
        return err;
    }
    copyFromFloat(block->data_type, data.get(), count, block->synthetic);
    return 0;
}

// The dimension, or null if there is none with this number
DIMS* findDim(int handle, int ndim)
{
    DATA_BLOCK* block = getIdamDataBlock(handle);
    if (block == nullptr || block->dims == nullptr || ndim < 0 || (unsigned int)ndim >= block->rank) {
        return nullptr;
    }
    return &block->dims[ndim];
}

} // namespace

int generateIdamSyntheticData(int handle)
{
    DATA_BLOCK* block = getIdamDataBlock(handle);
    if (block == nullptr) return 0;
    return generateSynthetic(block, block->data, block->data_n, __func__);
}

int generateIdamSyntheticDimData(int handle, int ndim)
{
    DIMS* dim = findDim(handle, ndim);
    if (dim == nullptr) return 0;
    return generateSynthetic(dim, dim->dim, dim->dim_n, __func__);
}

int generateIdamDataError(int handle)
{
    DATA_BLOCK* block = getIdamDataBlock(handle);
    if (block == nullptr) return 0;
    // (getIdamData: the synthetic data if they are in use, and nothing if the data are bad)
    const int err = generateModelErrors(block, getIdamData(handle), block->data_n, __func__);
    clearUnsetErrors(block, block->data_n);
    return err;
}

int generateIdamDimDataError(int handle, int ndim)
{
    DIMS* dim = findDim(handle, ndim);
    if (dim == nullptr) return 0;
    const int err = generateModelErrors(dim, getIdamDimData(handle, ndim), dim->dim_n, __func__);
    clearUnsetErrors(dim, dim->dim_n);
    return err;
}
