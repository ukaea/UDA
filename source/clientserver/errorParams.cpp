#include "errorParams.h"

#include "udaDefines.h"
#include "udaErrors.h"

static int check_count(int* count, bool has_data)
{
    const bool too_many = *count > MAXERRPARAMS;
    if (too_many || *count < 0) {
        *count = 0;
    }
    return too_many && has_data ? UDA_INVALID_ERROR_MODEL : 0;
}

int uda::checkErrorParams(DATA_BLOCK* data_block)
{
    return check_count(&data_block->error_param_n, data_block->data_n != 0);
}

int uda::checkDimErrorParams(DATA_BLOCK* data_block)
{
    if (data_block->dims == nullptr) {
        return 0;
    }
    int err = 0;
    for (unsigned int i = 0; i < data_block->rank; ++i) {
        const int dim_err = check_count(&data_block->dims[i].error_param_n, data_block->data_n != 0);
        err = err != 0 ? err : dim_err;
    }
    return err;
}
