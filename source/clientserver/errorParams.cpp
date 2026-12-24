#include "errorParams.h"

#include "udaDefines.h"
#include "udaErrors.h"

static int check_count(int* count, int model, bool has_data, uda::ErrorParamsFrom from)
{
    const bool too_many = *count > MAXERRPARAMS;
    if (too_many || *count < 0) {
        *count = 0;
    }
    const bool unused = !has_data || (from == uda::ErrorParamsFrom::PLUGIN && model == ERROR_MODEL_UNKNOWN);
    return too_many && !unused ? UDA_INVALID_ERROR_MODEL : 0;
}

int uda::checkErrorParams(DATA_BLOCK* data_block, ErrorParamsFrom from)
{
    return check_count(&data_block->error_param_n, data_block->error_model, data_block->data_n != 0, from);
}

int uda::checkDimErrorParams(DATA_BLOCK* data_block, ErrorParamsFrom from)
{
    if (data_block->dims == nullptr) {
        return 0;
    }
    int err = 0;
    for (unsigned int i = 0; i < data_block->rank; ++i) {
        DIMS& dim = data_block->dims[i];
        const int dim_err = check_count(&dim.error_param_n, dim.error_model, data_block->data_n != 0, from);
        err = err != 0 ? err : dim_err;
    }
    return err;
}
