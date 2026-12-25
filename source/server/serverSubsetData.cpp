//--------------------------------------------------------------------------------------------------------------------
// Serverside Data Subsetting Operations Data
//
// Return Codes:    0 => OK, otherwise Error
//
//--------------------------------------------------------------------------------------------------------------------

// Server-support: the subset operation only. It must not depend on server request parsing, the server environment
// or the plugin list, so that it can be shared by the server and the plugin support library (nested callPlugin()).
// Server-side request parsing lives in serverParseServerSide.cpp.

#include <type_traits>
#include "serverSubsetData.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cfloat>
#include <cerrno>
#include <vector>
#include <string>
#include <utility>
#if defined(__GNUC__)
#  include <strings.h>
#else
#  define strncasecmp _strnicmp
#endif

#include <logging/logging.h>
#include <clientserver/printStructs.h>
#include <clientserver/errorLog.h>
#include <clientserver/udaDiagnostics.h>
#include <clientserver/actionStructs.h>
#include <clientserver/udaTypes.h>
#include <structures/struct.h>
#include <clientserver/initStructs.h>
#include <clientserver/compressDimInternal.h>
#include <clientserver/stringUtils.h>
#include <boost/algorithm/string.hpp>

//----------------------------------------------------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------------------------------------
// Manage Array Subsetting
//
// recognised subsetting operations: lt, le, eq, =, ==, ~=, ge, gt
// subsets like != can be made by combining two operations: lt and gt
//
// array reshaping operations look like "1:3,*,*" or "3,*" with the operator position identifying the dimension,
// * means ignore (use all dimension elements), n:m means elements n to m (array element numbering begins at 0)
//
// additional operations are:
//
//    reform - reduce the rank by 1 if the dimension length is 1 and the rank > 1


// todo:
//

static int get_subset_indices(const std::string& operation, DIMS* dim, double value, unsigned int* subset_indices);

// Number of elements visited by a loop over [start, end) in steps of |stride| (rounded up).
// Computed in a wide type so that no stride (including INT_MIN) can overflow.
static int subset_count(int start, int end, int stride)
{
    if (end <= start) {
        return 0;
    }
    const long long step = stride < 0 ? -(long long)stride : stride;
    return (int)(((long long)end - start + step - 1) / step);
}

// Narrow a parsed (long) index or stride to int, saturating instead of wrapping.
static int saturate_to_int(long value)
{
    return (int)std::min<long>(std::max<long>(value, std::numeric_limits<int>::min()), std::numeric_limits<int>::max());
}

int apply_sub_setting(const UDA_DIAGNOSTICS* diag, DIMS* dims, int rank, int dim_id,
                      char* data, int ndata, int data_type, int not_operation,
                      int start, int end, int start1, int end1, int stride, int* n, void** new_data);

int number_of_subsetting_operations(const ACTION* action) {
    switch (action->actionType) {
        case UDA_COMPOSITE_TYPE:
            // XML Based sub-setting
            if (action->composite.nsubsets == 0) {
                return 0;        // Nothing to Subset
            }
            return action->composite.nsubsets;
        case UDA_SERVER_SIDE_TYPE:
            // Client Requested sub-setting
            if (action->serverside.nsubsets == 0) {
                return 0;    // Nothing to Subset
            }
            return action->serverside.nsubsets;
        case UDA_SUBSET_TYPE:
            // Client Requested sub-setting
            return 1;
        default:
            return 0;
    }
}

// Size of the types of number that a structure member can have to be extracted and subset, 0 for any other
static size_t number_size(int type)
{
    switch (type) {
        case UDA_TYPE_DOUBLE:           return sizeof(double);
        case UDA_TYPE_FLOAT:            return sizeof(float);
        case UDA_TYPE_INT:
        case UDA_TYPE_UNSIGNED_INT:     return sizeof(int);
        case UDA_TYPE_SHORT:
        case UDA_TYPE_UNSIGNED_SHORT:   return sizeof(short);
        case UDA_TYPE_LONG:
        case UDA_TYPE_UNSIGNED_LONG:    return sizeof(long);
        case UDA_TYPE_LONG64:
        case UDA_TYPE_UNSIGNED_LONG64:  return sizeof(int64_t);
        default:                        return 0;
    }
}

// Replace an array of structures by the values of one member: a number, or an array whose dimensions follow those of the
// structures. The structures stay in the list of allocations of the caller, which frees them.
static int extract_member(const UDA_DIAGNOSTICS* diag, const USERDEFINEDTYPE* type, const COMPOUNDFIELD* member, DATA_BLOCK* data_block)
{
    const size_t size = number_size(member->atomictype);
    if (member->pointer || size == 0) {
        UDA_DIAG_THROW_ERROR(diag, 999, "Unable to extract the structure member: only numbers and arrays of numbers held in the structure can be");
    }

    const int structures = data_block->data_n;
    const int count = member->count;
    const int member_rank = count == 1 ? 0 : std::max(member->rank, 1);
    if (structures < 0 || count < 1 || (structures > 0 && data_block->data == nullptr) ||
        (member->shape == nullptr && member_rank > 1)) {
        UDA_DIAG_THROW_ERROR(diag, 999, "Unable to extract the structure member: its data or its shape are missing");
    }

    auto data = (char*)malloc(std::max<size_t>((size_t)structures * count, 1) * size);
    if (data == nullptr) {
        UDA_DIAG_THROW_ERROR(diag, 999, "Unable to allocate memory for the structure member");
    }
    for (int j = 0; j < structures; j++) {
        const char* values = &data_block->data[(size_t)j * type->size + member->offset];
        for (int k = 0; k < count; k++) {       // the first dimension is the fastest: that of the structures
            memcpy(&data[((size_t)k * structures + j) * size], &values[k * size], size);
        }
    }

    if (member_rank > 0) {
        const int rank = (int)data_block->rank;
        data_block->dims = (DIMS*)realloc((void*)data_block->dims, (rank + member_rank) * sizeof(DIMS));
        for (int k = 0; k < member_rank; k++) {
            DIMS* dim = &data_block->dims[rank + k];
            initDimBlock(dim);
            dim->dim_n = member->shape == nullptr ? count : member->shape[k];
            dim->data_type = UDA_TYPE_UNSIGNED_INT;
            dim->compressed = 1;
            dim->method = 0;
            dim->dim0 = 0.0;
            dim->diff = 1.0;
        }
        data_block->rank = rank + member_rank;
    }

    data_block->data = data;
    data_block->data_n = structures * count;
    data_block->data_type = member->atomictype;
    data_block->opaque_type = UDA_OPAQUE_TYPE_UNKNOWN;
    data_block->opaque_count = 0;
    data_block->opaque_block = nullptr;
    return 0;
}

// A data source can report success without supplying an array. Returns non-zero, with an error, for a dimension that has
// points but no values.
static int check_dim_values(const UDA_DIAGNOSTICS* diag, const DIMS* dim, int dim_id)
{
    if (dim->dim_n > 0 && dim->dim == nullptr) {
        const std::string message = "Unable to subset dimension " + std::to_string(dim_id) + ": it has points but no values";
        UDA_DIAG_THROW_ERROR(diag, 999, message.c_str());
    }
    return 0;
}

// The number of values that the dimensions need: exact up to the number that there are, and above that only some larger
// number. A dimension without points is counted as one of length `least`.
static long long values_needed(const DATA_BLOCK* data_block, int least)
{
    long long needed = 1;
    for (unsigned int i = 0; i < data_block->rank; i++) {
        const int length = std::max(data_block->dims[i].dim_n, least);
        if (length == 0) {
            return 0;
        }
        if (needed <= data_block->data_n) {     // once there are too many it is enough to look for a length of 0
            needed *= length;
        }
    }
    return needed;
}

#define THROW_IF_SHORTER_THAN_DIMS(DIAG, DATA_BLOCK, LEAST) \
    if (values_needed(DATA_BLOCK, LEAST) > (DATA_BLOCK)->data_n) { \
        UDA_DIAG_THROW_ERROR(DIAG, 999, "Unable to subset the data: there are fewer values than its dimensions need"); \
    }

int process_subset_operation(const UDA_DIAGNOSTICS* diag, int ii, SUBSET subset, DATA_BLOCK* data_block, LOGMALLOCLIST*)
{
    int n_bound = subset.nbound;                        // the Number of operations in the set

    // treat x[0] as a no-op when x is a scalar
    const bool whole_scalar = n_bound == 1
        && (subset.lbindex[0].init && subset.lbindex[0].value == 0)
        && (subset.ubindex[0].init && subset.ubindex[0].value == 1)
        && data_block->rank == 0;

    // Structures: the member replaces them before the operations are applied. The name is case sensitive. Data that are
    // not structures are used as they are: the data source may have chosen the member itself.
    if (data_block->opaque_type == UDA_OPAQUE_TYPE_STRUCTURES
            && subset.member[0] != '\0'
            && data_block->opaque_block != nullptr) {
        auto udt = (USERDEFINEDTYPE*)data_block->opaque_block;
        const COMPOUNDFIELD* member = nullptr;
        for (int i = 0; i < udt->fieldcount && member == nullptr; i++) {
            if (STR_EQUALS(udt->compoundfield[i].name, subset.member)) {
                member = &udt->compoundfield[i];
            }
        }
        if (member == nullptr) {
            const std::string msg = std::string("The data structure has no member with the name ") + subset.member;
            UDA_DIAG_THROW_ERROR(diag, 999, msg.c_str());
        }
        if (int member_err = extract_member(diag, udt, member, data_block)) {
            return member_err;
        }
    }

    if (whole_scalar) {
        return 0;
    }

    for (int j = 0; j < n_bound; j++) {                        // Process each operation separately

        double value = subset.bound[j];
        std::string operation = subset.operation[j];                // a single operation
        int dim_id = subset.dimid[j];                    // applied to this dimension (if -1 then to data only!)

        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "[%d][%d]Value = %e, Operation = %s, DIM id = %d, Reform = %d\n", ii, j, value, operation.c_str(), dim_id, subset.reform);

        if (dim_id < 0 || dim_id >= (int)data_block->rank) {
            UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "DIM id = %d,  Rank = %d, Test = %d \n",
                    dim_id, data_block->rank, dim_id >= (int)data_block->rank);
            udaPrintDataBlock(diag, *data_block);
            UDA_DIAG_THROW_ERROR(diag, 9999, "Data Subsetting is Impossible as the subset Dimension is not Compatible with the Rank of the Signal");
            return 9999;
        }

        //----------------------------------------------------------------------------------------------------------------------------
        // Subset this Dimension ?

        if (operation == "*") {
            continue;
        }                // This means No subset - Part of an array Reshape Operation

        if (operation[0] == ':'
                && (subset.lbindex[j].init ? subset.lbindex[j].value : 0) == 0
                && (subset.ubindex[j].init ? subset.lbindex[j].value : data_block->dims[dim_id].dim_n) == data_block->dims[dim_id].dim_n
                && (subset.stride[j].init ? subset.stride[j].value : 1) == 1) {
            continue;    // subset spans the complete dimension
        }

        // Rank is final here (structure extraction above may raise it). Reject before allocating anything.
        if (data_block->rank > 2) {
            UDA_DIAG_THROW_ERROR(diag, 9999, "Sub-setting data is only supported for rank 1 and 2 arrays");
        }

        //----------------------------------------------------------------------------------------------------------------------------
        // Decompress the dimensional data if necessary & free Heap Associated with Compression

        DIMS new_dim;
        initDimBlock(&new_dim);                    // Holder for the Sub-setted Dimension (part copy of the original)

        auto dim = &(data_block->dims[dim_id]);                // the original dimension to be subset

        // Can't preserve the compressed status after the subset has been applied
        if (int expand_err = expandDim(dim)) {
            UDA_DIAG_THROW_ERROR(diag, expand_err, "Unable to uncompress the dimension before subsetting");
        }

        //----------------------------------------------------------------------------------------------------------------------------
        // Copy all existing Dimension Information to working structure

        new_dim = *dim;
        new_dim.dim_n = 0;
        new_dim.dim = nullptr;

        new_dim.errhi = nullptr;
        new_dim.errlo = nullptr;

        //----------------------------------------------------------------------------------------------------------------------------
        // Subset Operations: Identify subset indices

        // Sub-setting Indices

//        int start = -1;                 // Starting Index satisfying the operation
//        int end = -1;                   // Ending Index
        int start1 = -1;
        int end1 = -1;

        // Test for Array Reshaping Operations

        int reshape = 0;                // Sub-setting has been defined using array indexing notation

        // A NOT operator ("!=", "!~=", "!<", ... or the word "ne") => One or Two subsets
        auto not_operation = (operation[0] == '!' || boost::iequals(operation, "ne"));

        if (operation[0] == '*') {
            continue;        // This means No dimensional subset - Part of an array Reshape Operation
        }

        int dim_n = 0;

        int start = 0;
        int end = dim->dim_n;
        int stride = 1;

        if (operation[0] == ':') {                  // Reshape Operation - Index Range Specified
            auto maybe_start = subset.lbindex[j];         // Number before the first :
            auto maybe_end = subset.ubindex[j];           // Number after the first :
            auto maybe_stride = subset.stride[j];     // Number after the second :

            start = saturate_to_int(maybe_start.init ? maybe_start.value : 0);
            if (start < 0) {
                start = dim->dim_n + start;
            }

            end = saturate_to_int(maybe_end.init ? maybe_end.value : dim->dim_n);
            if (end < 0) {
                end = dim->dim_n + end;
            }
            const bool empty_slice = (start == end);        // [N:N] selects nothing and is not an error

            const long raw_stride = maybe_stride.init ? maybe_stride.value : 1;
            if (raw_stride == 0) {
                UDA_DIAG_THROW_ERROR(diag, 999, "stride must not be zero");
            }
            // No limit is needed on the stride: the element count and the loop indices are computed in long long (see
            // subset_count and apply_sub_setting_for_type), so no int start, end or stride can overflow, and a stride
            // longer than the range simply visits one element.
            stride = saturate_to_int(raw_stride);
            if (end > dim->dim_n) {
                end = dim->dim_n;
            }
            if (start < 0 || start > dim->dim_n || (start == dim->dim_n && !empty_slice)) {
                UDA_DIAG_THROW_ERROR(diag, 999, "start is outside the dimension");
            }
            if (start > end) {
                UDA_DIAG_THROW_ERROR(diag, 999, "start must be before end");
            }
            reshape = 1;
            dim_n = subset_count(start, end, stride);
        }

        if (operation[0] == '#') {            // Reshape Operation - Highest array position (last value)
            if (dim->dim_n < 1) {
                UDA_DIAG_THROW_ERROR(diag, 999, "an empty dimension has no last element");
            }
            start = dim->dim_n - 1;
            end = dim->dim_n;
            reshape = 1;
            dim_n = 1;
        }

        // Create an Array of Indices satisfying the criteria

        if (!reshape) {

            if (int dim_err = check_dim_values(diag, dim, dim_id)) {
                return dim_err;
            }

            auto subset_indices = (unsigned int*)malloc(dim->dim_n * sizeof(unsigned int));

            // Negated comparisons map onto a single complementary comparison (one contiguous range)
            if (operation == "!<") {
                operation = ">=";
                not_operation = false;
            } else if (operation == "!>") {
                operation = "<=";
                not_operation = false;
            } else if (operation == "!<=") {
                operation = ">";
                not_operation = false;
            } else if (operation == "!>=") {
                operation = "<";
                not_operation = false;
            }

            if ((dim_n = get_subset_indices(operation, dim, value, subset_indices)) == 0) {
                free(subset_indices);
                UDA_DIAG_THROW_ERROR(diag, 9999, "No Data were found that satisfies a subset");
            }

            // Start and (exclusive) End of Subset Ranges, as consumed by apply_sub_setting

            start = (int)subset_indices[0];
            end = (int)subset_indices[dim_n - 1] + 1;

            if (not_operation && dim_n > 1) {        // Double Range	?
                if (dim_n == dim->dim_n) {
                    not_operation = false;            // No Second Range found so switch OFF NOT Operation
                } else {
                    bool gap = false;
                    for (int k = 0; k < dim_n; k++) {
                        if (subset_indices[k] != subset_indices[0] + k) {
                            end = (int)subset_indices[k - 1] + 1;
                            start1 = (int)subset_indices[k];
                            end1 = (int)subset_indices[dim_n - 1] + 1;
                            gap = true;
                            break;
                        }
                    }
                    if (!gap) {
                        not_operation = false;        // Excluded value was at an end: only one range
                    }
                }
            }

            int expected = end - start;
            if (not_operation && dim_n > 1) {
                expected += end1 - start1;
            }
            if (dim_n != expected) {        // Dimension array is Not well ordered!
                free(subset_indices);
                UDA_DIAG_THROW_ERROR(diag, 9999, "The Dimensional Array is Not Ordered, or the subset excludes non-contiguous elements: Unable to Subset");
            }
            free(subset_indices);
        }

        new_dim.dim_n = dim_n;

        // The arrays that are read below, unless nothing is selected. (Errors that are missing are left out.)
        if (dim_n > 0) {
            if (int dim_err = check_dim_values(diag, dim, dim_id)) {
                return dim_err;
            }
            if (data_block->data == nullptr && (data_block->rank == 1 || data_block->dims[1 - dim_id].dim_n > 0)) {
                UDA_DIAG_THROW_ERROR(diag, 999, "Unable to subset the data: there are points but no values");
            }
            if (number_size(data_block->data_type) != 0) {      // any other type is refused below
                THROW_IF_SHORTER_THAN_DIMS(diag, data_block, 0)
            }
        }

        //----------------------------------------------------------------------------------------------------------------------------
        // Build the New Sub-setted Dimension

        udaPrintDataBlock(diag, *data_block);
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "\n\n\n*** dim->data_type: %d\n\n\n", dim->data_type);
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "\n\n\n*** dim->errhi != nullptr: %d\n\n\n", dim->errhi != nullptr);
        UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "\n\n\n*** dim->errlo != nullptr: %d\n\n\n", dim->errlo != nullptr);

        int n;
        int ierr = 0;

        if ((ierr = apply_sub_setting(diag, dim, 1, dim_id, dim->dim, dim_n, dim->data_type, not_operation,
                                        start, end, start1, end1, stride, &n, (void**)&new_dim.dim)) != 0) {
            return ierr;
        }

        if (dim->errhi != nullptr && dim->error_type != UDA_TYPE_UNKNOWN) {
            if ((ierr = apply_sub_setting(diag, dim, 1, dim_id, dim->errhi, dim_n, dim->error_type, not_operation,
                                            start, end, start1, end1, stride, &n, (void**)&new_dim.errhi)) != 0)
                return ierr;
        }

        if (dim->errlo != nullptr && dim->error_type != UDA_TYPE_UNKNOWN) {
            if ((ierr = apply_sub_setting(diag, dim, 1, dim_id, dim->errlo, dim_n, dim->error_type, not_operation,
                                            start, end, start1, end1, stride, &n, (void**)&new_dim.errlo)) != 0)
                return ierr;
        }

        //-----------------------------------------------------------------------------------------------------------------------
        // Reshape and Save the Subsetted Data

        udaPrintDataBlock(diag, *data_block);

        int n_data;
        char* new_data;

        if ((ierr = apply_sub_setting(diag, data_block->dims, data_block->rank, dim_id, data_block->data,
                                        data_block->data_n, data_block->data_type, not_operation,
                                        start, end, start1, end1, stride, &n_data, (void**)&new_data)) != 0) {
            return ierr;
        }

        char* new_errhi;

        if (data_block->error_type != UDA_TYPE_UNKNOWN && data_block->errhi != nullptr) {
            if ((ierr = apply_sub_setting(diag, data_block->dims, data_block->rank, dim_id, data_block->errhi,
                                            data_block->data_n, data_block->error_type, not_operation,
                                            start, end, start1, end1, stride, &n, (void**)&new_errhi)) != 0) {
                return ierr;
            }
            free(data_block->errhi);                // Free Original Heap
            data_block->errhi = new_errhi;                // Replace with the Reshaped Array
        }

        char* new_errlo;

        if (data_block->error_type != UDA_TYPE_UNKNOWN && data_block->errlo != nullptr) {
            if ((ierr = apply_sub_setting(diag, data_block->dims, data_block->rank, dim_id, data_block->errlo,
                                            data_block->data_n, data_block->error_type, not_operation,
                                            start, end, start1, end1, stride, &n, (void**)&new_errlo)) != 0) {
                return ierr;
            }
            free(data_block->errlo);                // Free Original Heap
            data_block->errlo = new_errlo;                // Replace with the Reshaped Array
        }

        data_block->data_n = n_data;

        free(data_block->data);                // Free Original Heap
        data_block->data = new_data;                    // Replace with the Reshaped Array

        // replace the Original Dimensional Structure with the New Subsetted Structure unless a
        // REFORM [Rank Reduction] has been requested and the dimension length is 1 (this has no effect on the Data Array items)

        // Free Heap associated with the original Dimensional Structure Array

        free(dim->dim);
        free(dim->errlo);
        free(dim->errhi);

        dim->dim = nullptr;
        dim->errlo = nullptr;
        dim->errhi = nullptr;

        // Save the reshaped Dimension or Reform the whole

        data_block->dims[dim_id] = new_dim;                            // Replace with the subsetted dimension
    }

    return 0;
}

// Correct the number of the time dimension when a dimension is removed
static void remove_from_order(DATA_BLOCK* data_block, int dim_id)
{
    if (data_block->order == dim_id) {
        data_block->order = -1;                                // No Time Dimension
    } else if (data_block->order > dim_id) {
        data_block->order = data_block->order - 1;
    }
}

int reform_data(const UDA_DIAGNOSTICS* diag, DATA_BLOCK* data_block)
{
    int j = 0;
    while (j < (int)data_block->rank) {
        if (data_block->dims[j].dim_n > 1) {
            j++;
        } else {            // the next dimension takes this place, so look at it again
            UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Reforming Dimension %d\n", j);

            data_block->dims[j].compressed = 0;
            data_block->dims[j].method = 0;

            if (data_block->dims[j].dim != nullptr) free(data_block->dims[j].dim);
            if (data_block->dims[j].errlo != nullptr) free(data_block->dims[j].errlo);
            if (data_block->dims[j].errhi != nullptr) free(data_block->dims[j].errhi);
            if (data_block->dims[j].sams != nullptr) free(data_block->dims[j].sams);
            if (data_block->dims[j].offs != nullptr) free(data_block->dims[j].offs);
            if (data_block->dims[j].ints != nullptr) free(data_block->dims[j].ints);

            for (int k = j + 1; k < (int)data_block->rank; k++) {
                data_block->dims[k - 1] = data_block->dims[k];            // Shift array contents
            }

            remove_from_order(data_block, j);

            data_block->rank = data_block->rank - 1;                        // Reduce the Rank
        }
    }
    return 0;
}

// Is the name of a function's argument followed by "= value)"?
static bool has_value(const char* argument)
{
    const char* value = strchr(argument, '=');
    return value != nullptr && strchr(value, ')') != nullptr;
}

// Read the number in "dim_id = number)". Returns false if there is anything else
static bool dimension_number(const char* argument, int* dim_id)
{
    const char* text = strchr(argument, '=') + 1;
    char* end = nullptr;
    const long number = strtol(text, &end, 10);
    if (end == text || end[strspn(end, " ")] != ')') {
        return false;
    }
    *dim_id = saturate_to_int(number);
    return true;
}

#define THROW_IF_NO_VALUE(DIAG, ARGUMENT) \
    if (!has_value(ARGUMENT)) { \
        UDA_DIAG_THROW_ERROR(DIAG, 999, "Function Syntax Error: an argument must have the form name=value and be followed by )"); \
    }

// The functions that calculate with the values know these types only. Data with no points may have any type
#define THROW_IF_NOT_FLOATING_POINT(DIAG, DATA_BLOCK) \
    if ((DATA_BLOCK)->data_n > 0 && (DATA_BLOCK)->data_type != UDA_TYPE_FLOAT && (DATA_BLOCK)->data_type != UDA_TYPE_DOUBLE) { \
        UDA_DIAG_THROW_ERROR(DIAG, 999, "This subset function works only on data of type float or double"); \
    }

// The error values belong to the data that a minimum or maximum was chosen from, not to the result. An error model stays:
// it is applied to the values of the result.
static void drop_error_values(DATA_BLOCK* data_block)
{
    if (data_block->errhi == nullptr && data_block->errlo == nullptr) {
        return;
    }
    free(data_block->errhi);
    free(data_block->errlo);
    data_block->errhi = nullptr;
    data_block->errlo = nullptr;
    data_block->errasymmetry = 0;
    data_block->error_type = UDA_TYPE_UNKNOWN;
}

int apply_minimum(const UDA_DIAGNOSTICS* diag, SUBSET subset, DATA_BLOCK* data_block)
{
    int dim_id = 0;

    if (data_block->rank >= 1) {
        const char* argument = strstr(subset.function, "dim_id");
        if (argument != nullptr) {
            THROW_IF_NO_VALUE(diag, argument)
            if (!dimension_number(argument, &dim_id)) {
                UDA_DIAG_THROW_ERROR(diag, 999, "Function Syntax Error: dim_id must be the number of a dimension");
            }
        }
    }

    if (dim_id < 0 || dim_id >= (int)data_block->rank) {
        UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "Function Syntax Error -  dim_id = %d,  Rank = %d\n", dim_id,
                data_block->rank);
        UDA_DIAG_THROW_ERROR(diag, 999, "The dimension ID identified via the subset function is outside the rank bounds of the array!");
    }

    if (data_block->data_n < 1 || data_block->data == nullptr) {
        UDA_DIAG_THROW_ERROR(diag, 999, "An empty selection has no minimum or maximum");
    }

    THROW_IF_NOT_FLOATING_POINT(diag, data_block)
    if (data_block->rank > 2) {
        UDA_DIAG_THROW_ERROR(diag, 999, "The minimum and maximum are only for data with one or two dimensions");
    }
    THROW_IF_SHORTER_THAN_DIMS(diag, data_block, 1)     // the first value is used whatever the lengths
    drop_error_values(data_block);

    switch (data_block->data_type) {
        case UDA_TYPE_FLOAT: {
            auto dp = (float*)data_block->data;
            float min = dp[0];
            switch (data_block->rank) {
                case 0: {            // Ignore function dim_id argument
                    for (int j = 1; j < data_block->data_n; j++)
                        if (dp[j] < min) {
                            min = dp[j];
                        }
                    dp[0] = min;
                    data_block->data = (char*)realloc((void*)dp, sizeof(float));        // Reduce array size
                    data_block->data_n = 1;
                    break;
                }
                case 1: {
                    for (int j = 1; j < data_block->dims[0].dim_n; j++) {
                        if (dp[j] < min) {
                            min = dp[j];
                        }
                    }
                    dp[0] = min;
                    data_block->data = (char*)realloc((void*)dp, sizeof(float));        // Reduce array size
                    data_block->rank = 0;
                    data_block->data_n = 1;
                    free(data_block->dims[0].dim);
                    free(data_block->dims);
                    data_block->dims = nullptr;
                    break;
                }
                case 2: {
                    float* ddp;
                    if (dim_id == 0) {
                        ddp = (float*)malloc(data_block->dims[1].dim_n * sizeof(float));
                        for (int i = 0; i < data_block->dims[1].dim_n; i++) {
                            min = dp[i * data_block->dims[0].dim_n];
                            for (int j = 1; j < data_block->dims[0].dim_n; j++) {
                                int k = j + i * data_block->dims[0].dim_n;
                                if (dp[k] < min) {
                                    min = dp[k];
                                }
                            }
                            ddp[i] = min;
                        }
                        free(dp);
                        data_block->rank = 1;
                        data_block->data_n = data_block->dims[1].dim_n;
                        data_block->data = (char*)ddp;
                        free(data_block->dims[0].dim);
                        data_block->dims[0] = data_block->dims[1];
                    } else {
                        ddp = (float*)malloc(data_block->dims[0].dim_n * sizeof(float));
                        for (int j = 0; j < data_block->dims[0].dim_n; j++) {
                            min = dp[j];
                            for (int i = 1; i < data_block->dims[1].dim_n; i++) {
                                int k = j + i * data_block->dims[0].dim_n;
                                if (dp[k] < min) {
                                    min = dp[k];
                                }
                            }
                            ddp[j] = min;
                        }
                        free(dp);
                        data_block->rank = 1;
                        data_block->data_n = data_block->dims[0].dim_n;
                        data_block->data = (char*)ddp;
                        free(data_block->dims[1].dim);
                        break;
                    }
                    break;
                }

                default:
                    break;
            }
            break;
        }

        case UDA_TYPE_DOUBLE: {
            auto dp = (double*)data_block->data;
            double min = dp[0];
            switch (data_block->rank) {
                case 0: {            // Ignore function dim_id argument
                    for (int j = 1; j < data_block->data_n; j++)
                        if (dp[j] < min) {
                            min = dp[j];
                        }
                    dp[0] = min;
                    data_block->data = (char*)realloc((void*)dp, sizeof(double));        // Reduce array size
                    data_block->data_n = 1;
                    break;
                }
                case 1: {
                    for (int j = 1; j < data_block->dims[0].dim_n; j++) {
                        if (dp[j] < min) {
                            min = dp[j];
                        }
                    }
                    dp[0] = min;
                    data_block->data = (char*)realloc((void*)dp, sizeof(double));        // Reduce array size
                    data_block->rank = 0;
                    data_block->data_n = 1;
                    free(data_block->dims[0].dim);
                    free(data_block->dims);
                    data_block->dims = nullptr;
                    break;
                }
                case 2: {
                    double* ddp;
                    if (dim_id == 0) {
                        ddp = (double*)malloc(data_block->dims[1].dim_n * sizeof(double));
                        for (int i = 0; i < data_block->dims[1].dim_n; i++) {
                            min = dp[i * data_block->dims[0].dim_n];
                            for (int j = 1; j < data_block->dims[0].dim_n; j++) {
                                int k = j + i * data_block->dims[0].dim_n;
                                if (dp[k] < min) {
                                    min = dp[k];
                                }
                            }
                            ddp[i] = min;
                        }
                        free(dp);
                        data_block->rank = 1;
                        data_block->data_n = data_block->dims[1].dim_n;
                        data_block->data = (char*)ddp;
                        free(data_block->dims[0].dim);
                        data_block->dims[0] = data_block->dims[1];
                    } else {
                        ddp = (double*)malloc(data_block->dims[0].dim_n * sizeof(double));
                        for (int j = 0; j < data_block->dims[0].dim_n; j++) {
                            min = dp[j];
                            for (int i = 1; i < data_block->dims[1].dim_n; i++) {
                                int k = j + i * data_block->dims[0].dim_n;
                                if (dp[k] < min) {
                                    min = dp[k];
                                }
                            }
                            ddp[j] = min;
                        }
                        free(dp);
                        data_block->rank = 1;
                        data_block->data_n = data_block->dims[0].dim_n;
                        data_block->data = (char*)ddp;
                        free(data_block->dims[1].dim);
                        break;
                    }
                    break;
                }

                default:
                    break;
            }
            break;
        }

        default:
            break;
    }
    remove_from_order(data_block, dim_id);
    return 0;
}

int apply_maximum(const UDA_DIAGNOSTICS* diag, SUBSET subset, DATA_BLOCK* data_block)
{
    int dim_id = 0;

    if (data_block->rank >= 1) {
        const char* argument = strstr(subset.function, "dim_id");
        if (argument != nullptr) {
            THROW_IF_NO_VALUE(diag, argument)
            if (!dimension_number(argument, &dim_id)) {
                UDA_DIAG_THROW_ERROR(diag, 999, "Function Syntax Error: dim_id must be the number of a dimension");
            }
        }
    }

    if (dim_id < 0 || dim_id >= (int)data_block->rank) {
        UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "Function Syntax Error -  dim_id = %d,  Rank = %d\n", dim_id,
                data_block->rank);
        UDA_DIAG_THROW_ERROR(diag, 999, "The dimension ID identified via the subset function is outside the rank bounds of the array!");
    }

    if (data_block->data_n < 1 || data_block->data == nullptr) {
        UDA_DIAG_THROW_ERROR(diag, 999, "An empty selection has no minimum or maximum");
    }

    THROW_IF_NOT_FLOATING_POINT(diag, data_block)
    if (data_block->rank > 2) {
        UDA_DIAG_THROW_ERROR(diag, 999, "The minimum and maximum are only for data with one or two dimensions");
    }
    THROW_IF_SHORTER_THAN_DIMS(diag, data_block, 1)     // the first value is used whatever the lengths
    drop_error_values(data_block);

    switch (data_block->data_type) {
        case UDA_TYPE_FLOAT: {
            auto dp = (float*)data_block->data;
            float max = dp[0];
            switch (data_block->rank) {
                case 0: {            // Ignore function dim_id argument
                    for (int j = 1; j < data_block->data_n; j++) {
                        if (dp[j] > max) {
                            max = dp[j];
                        }
                    }
                    dp[0] = max;
                    data_block->data = (char*)realloc((void*)dp, sizeof(float));        // Reduce array size
                    data_block->data_n = 1;
                    break;
                }
                case 1: {
                    for (int j = 1; j < data_block->dims[0].dim_n; j++) {
                        if (dp[j] > max) {
                            max = dp[j];
                        }
                    }
                    dp[0] = max;
                    data_block->data = (char*)realloc((void*)dp, sizeof(float));        // Reduce array size
                    data_block->rank = 0;
                    data_block->data_n = 1;
                    free(data_block->dims[0].dim);
                    free(data_block->dims);
                    data_block->dims = nullptr;
                    break;
                }
                case 2: {
                    float* ddp;
                    if (dim_id == 0) {
                        ddp = (float*)malloc(data_block->dims[1].dim_n * sizeof(float));
                        for (int i = 0; i < data_block->dims[1].dim_n; i++) {
                            max = dp[i * data_block->dims[0].dim_n];
                            for (int j = 1; j < data_block->dims[0].dim_n; j++) {
                                int k = j + i * data_block->dims[0].dim_n;
                                if (dp[k] > max) {
                                    max = dp[k];
                                }
                            }
                            ddp[i] = max;
                        }
                        free(dp);
                        data_block->rank = 1;
                        data_block->data_n = data_block->dims[1].dim_n;
                        data_block->data = (char*)ddp;
                        free(data_block->dims[0].dim);
                        data_block->dims[0] = data_block->dims[1];
                    } else {
                        ddp = (float*)malloc(data_block->dims[0].dim_n * sizeof(float));
                        for (int j = 0; j < data_block->dims[0].dim_n; j++) {
                            max = dp[j];
                            for (int i = 1; i < data_block->dims[1].dim_n; i++) {
                                int k = j + i * data_block->dims[0].dim_n;
                                if (dp[k] > max) {
                                    max = dp[k];
                                }
                            }
                            ddp[j] = max;
                        }
                        free(dp);
                        data_block->rank = 1;
                        data_block->data_n = data_block->dims[0].dim_n;
                        data_block->data = (char*)ddp;
                        free(data_block->dims[1].dim);
                        break;
                    }
                    break;
                }

                default:
                    break;
            }
            break;
        }

        case UDA_TYPE_DOUBLE: {
            auto dp = (double*)data_block->data;
            double max = dp[0];
            switch (data_block->rank) {
                case 0: {            // Ignore function dim_id argument
                    for (int j = 1; j < data_block->data_n; j++)
                        if (dp[j] > max) {
                            max = dp[j];
                        }
                    dp[0] = max;
                    data_block->data = (char*)realloc((void*)dp, sizeof(double));        // Reduce array size
                    data_block->data_n = 1;
                    break;
                }
                case 1: {
                    for (int j = 1; j < data_block->dims[0].dim_n; j++) {
                        if (dp[j] > max) {
                            max = dp[j];
                        }
                    }
                    dp[0] = max;
                    data_block->data = (char*)realloc((void*)dp, sizeof(double));        // Reduce array size
                    data_block->rank = 0;
                    data_block->data_n = 1;
                    free(data_block->dims[0].dim);
                    free(data_block->dims);
                    data_block->dims = nullptr;
                    break;
                }
                case 2: {
                    double* ddp;
                    if (dim_id == 0) {
                        ddp = (double*)malloc(data_block->dims[1].dim_n * sizeof(double));
                        for (int i = 0; i < data_block->dims[1].dim_n; i++) {
                            max = dp[i * data_block->dims[0].dim_n];
                            for (int j = 1; j < data_block->dims[0].dim_n; j++) {
                                int k = j + i * data_block->dims[0].dim_n;
                                if (dp[k] > max) {
                                    max = dp[k];
                                }
                            }
                            ddp[i] = max;
                        }
                        free(dp);
                        data_block->rank = 1;
                        data_block->data_n = data_block->dims[1].dim_n;
                        data_block->data = (char*)ddp;
                        free(data_block->dims[0].dim);
                        data_block->dims[0] = data_block->dims[1];
                    } else {
                        ddp = (double*)malloc(data_block->dims[0].dim_n * sizeof(double));
                        for (int j = 0; j < data_block->dims[0].dim_n; j++) {
                            max = dp[j];
                            for (int i = 1; i < data_block->dims[1].dim_n; i++) {
                                int k = j + i * data_block->dims[0].dim_n;
                                if (dp[k] > max) {
                                    max = dp[k];
                                }
                            }
                            ddp[j] = max;
                        }
                        free(dp);
                        data_block->rank = 1;
                        data_block->data_n = data_block->dims[0].dim_n;
                        data_block->data = (char*)ddp;
                        free(data_block->dims[1].dim);
                        break;
                    }
                    break;
                }

                default:
                    break;
            }
            break;
        }

        default:
            break;
    }
    remove_from_order(data_block, dim_id);
    return 0;
}

// Returns non-zero, with the data as they were, if the function names a dimension that cannot be counted
int apply_count(SUBSET subset, DATA_BLOCK* data_block)
{
    const char* p1 = strstr(subset.function, "dim_id");
    int dim_id = 0;
    if (p1 != nullptr && (!has_value(p1) || !dimension_number(p1, &dim_id) || dim_id < 0 ||
                          dim_id >= (int)data_block->rank)) {
        return 999;
    }
    auto count = (unsigned int*)malloc(sizeof(unsigned int));
    if (p1 == nullptr) {
        count[0] = (unsigned int)data_block->data_n;
        freeDataBlock(data_block);
        initDataBlock(data_block);
        data_block->data_n = 1;
        data_block->data = (char*)count;
        data_block->data_type = UDA_TYPE_UNSIGNED_INT;
    } else {
        count[0] = (unsigned int)data_block->dims[dim_id].dim_n;        // Preserve this value
        DIMS ddim = data_block->dims[dim_id];
        if (ddim.dim != nullptr) free(ddim.dim);
        if (ddim.errhi != nullptr) free(ddim.errhi);
        if (ddim.errlo != nullptr) free(ddim.errlo);
        if (ddim.sams != nullptr) free(ddim.sams);
        if (ddim.offs != nullptr) free(ddim.offs);
        if (ddim.ints != nullptr) free(ddim.ints);
        ddim.dim = nullptr;
        ddim.errhi = nullptr;
        ddim.errlo = nullptr;
        ddim.sams = nullptr;
        ddim.offs = nullptr;
        ddim.ints = nullptr;
        if (data_block->data != nullptr) free(data_block->data);
        if (data_block->errhi != nullptr) free(data_block->errhi);
        if (data_block->errlo != nullptr) free(data_block->errlo);
        data_block->data = nullptr;
        data_block->errhi = nullptr;
        data_block->errlo = nullptr;
        data_block->error_type = UDA_TYPE_UNKNOWN;
        data_block->error_param_n = 0;

        data_block->data_n = 1;
        for (unsigned int j = 0; j < data_block->rank - 1; j++) {
            if (j >= (unsigned int)dim_id) {
                data_block->dims[j] = data_block->dims[j + 1];        // skip over the target
            }
            data_block->data_n = data_block->data_n * data_block->dims[j].dim_n;
        }
        remove_from_order(data_block, dim_id);
        data_block->rank = data_block->rank - 1;
        data_block->data_type = UDA_TYPE_UNSIGNED_INT;

        count = (unsigned int*)realloc((void*)count, data_block->data_n * sizeof(unsigned int));
        for (int j = 1; j < data_block->data_n; j++) {
            count[j] = count[0];
        }
        data_block->data = (char*)count;
        data_block->data_units[0] = '\0';
        snprintf(data_block->data_label, STRING_LENGTH, "count(dim_id=%d)", dim_id);
    }

    return 0;
}

int apply_abs(SUBSET subset, DATA_BLOCK* data_block)
{
    switch (data_block->data_type) {
        case UDA_TYPE_FLOAT: {
            auto dp = (float*)data_block->data;
            for (int j = 0; j < data_block->data_n; j++) {
                dp[j] = fabsf(dp[j]);
            }
            break;
        }
        case UDA_TYPE_DOUBLE: {
            auto dp = (double*)data_block->data;
            for (int j = 0; j < data_block->data_n; j++) {
                dp[j] = fabs(dp[j]);
            }
            break;
        }
        default:
            break;
    }
    return 0;
}

int apply_const(const UDA_DIAGNOSTICS* diag, SUBSET subset, DATA_BLOCK* data_block)
{
    double value = 0.0;                    // Zero data default
    const char* p1 = strstr(subset.function, "value");
    if (p1 != nullptr) {
        THROW_IF_NO_VALUE(diag, p1)
        const char* text = strchr(p1, '=') + 1;
        char* end = nullptr;
        value = strtod(text, &end);
        if (end == text || end[strspn(end, " ")] != ')') {
            UDA_DIAG_THROW_ERROR(diag, 999, "Function Syntax Error: value must be a number");
        }
    }
    THROW_IF_NOT_FLOATING_POINT(diag, data_block)
    strcpy(data_block->data_label, subset.function);

    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "%s\n", subset.function);

    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "value = %f\n", value);

    if (data_block->errhi != nullptr) free(data_block->errhi);
    if (data_block->errlo != nullptr) free(data_block->errlo);
    data_block->errhi = nullptr;
    data_block->errlo = nullptr;
    data_block->error_type = UDA_TYPE_UNKNOWN;
    data_block->error_param_n = 0;

    data_block->data_units[0] = '\0';

    switch (data_block->data_type) {
        case UDA_TYPE_FLOAT: {
            auto dp = (float*)data_block->data;
            for (int j = 0; j < data_block->data_n; j++) {
                dp[j] = (float)value;
            }
            break;
        }
        case UDA_TYPE_DOUBLE: {
            auto dp = (double*)data_block->data;
            for (int j = 0; j < data_block->data_n; j++) {
                dp[j] = value;
            }
            break;
        }
        default:
            break;
    }
    return 0;
}

int apply_order(const UDA_DIAGNOSTICS* diag, SUBSET subset, DATA_BLOCK* data_block)
{
    const char* p1 = strstr(subset.function, "dim_id");
    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "%s\n", subset.function);
    if (p1 != nullptr) {
        THROW_IF_NO_VALUE(diag, p1)
        int order = -1;
        if (!dimension_number(p1, &order) || order < -1 || order >= (int)data_block->rank) {
            UDA_DIAG_THROW_ERROR(diag, 999, "Function Syntax Error: dim_id must be the number of a dimension, or -1 for no time dimension");
        }
        data_block->order = order;
    }
    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "order = %d\n", data_block->order);
    return 0;
}

// Changes array[outer][rows][columns][inner], of elements of the given size, into array[outer][columns][rows][inner]
static int exchange_middle(const UDA_DIAGNOSTICS* diag, char** array, size_t outer, size_t rows, size_t columns, size_t inner,
                           size_t size)
{
    const size_t run = inner * size;
    const size_t bytes = outer * rows * columns * run;
    if (*array == nullptr || bytes == 0) {
        return 0;
    }
    auto exchanged = (char*)malloc(bytes);
    if (exchanged == nullptr) {
        UDA_DIAG_THROW_ERROR(diag, 999, "rotateRZ: unable to allocate memory");
    }
    char* to = exchanged;
    for (size_t k = 0; k < outer; k++) {
        const char* from = *array + k * rows * columns * run;
        for (size_t i = 0; i < columns; i++) {
            for (size_t j = 0; j < rows; j++) {
                memcpy(to, from + (j * columns + i) * run, run);
                to += run;
            }
        }
    }
    free(*array);
    *array = exchanged;
    return 0;
}

int apply_rotate_rz(const UDA_DIAGNOSTICS* diag, SUBSET subset, DATA_BLOCK* data_block)
{
    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "%s\n", subset.function);
    if (data_block->rank != 3) {
        UDA_DIAG_THROW_ERROR(diag, 999, "The function rotateRZ only operates on rank 3 arrays");
    }
    int order = data_block->order;
    if (order < 0) {
        UDA_DIAG_THROW_ERROR(diag, 999, "The function rotateRZ expects a Time coordinate");
    }
    int type = data_block->data_type;
    if (type != UDA_TYPE_DOUBLE) {
        UDA_DIAG_THROW_ERROR(diag, 999, "The function rotateRZ is configured for type DOUBLE only");
    }
    if (values_needed(data_block, 0) != data_block->data_n) {   // each value has its place in the result
        UDA_DIAG_THROW_ERROR(diag, 999, "The function rotateRZ needs exactly as many values as the dimensions of the data have");
    }
    const bool has_errors = data_block->data_n != 0 && data_block->error_type != UDA_TYPE_UNKNOWN &&
                            (data_block->errhi != nullptr || data_block->errlo != nullptr);
    const bool byte_errors = data_block->error_type == UDA_TYPE_CHAR || data_block->error_type == UDA_TYPE_UNSIGNED_CHAR;
    const size_t error_size = byte_errors ? 1 : number_size(data_block->error_type);
    if (has_errors && error_size == 0) {
        UDA_DIAG_THROW_ERROR(diag, 999, "The function rotateRZ needs errors of a numeric type");
    }
    if (order == 1) {        // array[nz][nt][nr]
        UDA_DIAG_THROW_ERROR(diag, 999, "The function rotateRZ only operates on arrays with shape [nz][nr][nt] or [nt][nz][nr]");
    }
    if (order != 0 && order != 2) {
        UDA_DIAG_THROW_ERROR(diag, 999, "rotateRZ: Incorrect ORDER value found!");
    }

    // array[nz][nr][nt] -> [nr][nz][nt], or array[nt][nz][nr] -> [nt][nr][nz]
    DIMS& r = data_block->dims[order == 0 ? 1 : 0];
    DIMS& z = data_block->dims[order == 0 ? 2 : 1];
    if (data_block->data_n == 0) {      // no values to move
        std::swap(r, z);
        return 0;
    }
    const size_t nr = r.dim_n;
    const size_t nz = z.dim_n;
    const size_t outer = order == 0 ? 1 : data_block->dims[2].dim_n;
    const size_t inner = order == 0 ? data_block->dims[0].dim_n : 1;

    if (int err = exchange_middle(diag, &data_block->data, outer, nz, nr, inner, sizeof(double))) {
        return err;
    }
    if (has_errors) {
        if (int err = exchange_middle(diag, &data_block->errhi, outer, nz, nr, inner, error_size)) {
            return err;
        }
        if (data_block->errasymmetry) {     // otherwise the lower errors are not used
            if (int err = exchange_middle(diag, &data_block->errlo, outer, nz, nr, inner, error_size)) {
                return err;
            }
        }
    }
    std::swap(r, z);
    return 0;
}

// Is there nothing in the brackets of a function but the argument that it knows, if any? The name of the argument may be in
// upper case: it is replaced by the known one.
static bool only_known_argument(char* function, const char* known)
{
    const char* blank = " \t\r\n";
    char* name = strchr(function, '(');
    if (name == nullptr) {
        return true;
    }
    name++;
    name += strspn(name, blank);
    if (*name == ')') {
        return true;
    }
    const size_t length = strcspn(name, " \t\r\n=)");
    if (length == 0 || length != strlen(known) || strncasecmp(name, known, length) != 0) {
        return false;
    }
    memcpy(name, known, length);
    return true;
}

int apply_functions(const UDA_DIAGNOSTICS* diag, SUBSET subset, DATA_BLOCK* data_block)
{
    const bool changes_values = STR_ISTARTSWITH(subset.function, "abs") || STR_ISTARTSWITH(subset.function, "const") ||
                                STR_ISTARTSWITH(subset.function, "rotateRZ");
    if (changes_values && data_block->data_n > 0 && data_block->data == nullptr) {
        UDA_DIAG_THROW_ERROR(diag, 999, "Unable to apply the function to the data: there are points but no values");
    }

    const struct { const char* name; const char* argument; } functions[] = {
        {"minimum", "dim_id"}, {"maximum", "dim_id"}, {"count", "dim_id"}, {"order", "dim_id"}, {"const", "value"},
        {"abs", ""}, {"rotateRZ", ""}};
    for (const auto& function : functions) {
        if (STR_ISTARTSWITH(subset.function, function.name) && !only_known_argument(subset.function, function.argument)) {
            const std::string takes = function.argument[0] == '\0' ? std::string("no argument")
                                                                   : std::string("only the argument ") + function.argument + "=number";
            const std::string message = std::string("Function Syntax Error: ") + function.name + " takes " + takes;
            UDA_DIAG_THROW_ERROR(diag, 999, message.c_str());
        }
    }

    if (STR_ISTARTSWITH(subset.function, "minimum")) {        // Single scalar result
        return apply_minimum(diag, subset, data_block);
    }

    if (STR_ISTARTSWITH(subset.function, "maximum")) {        // Single scalar result
        return apply_maximum(diag, subset, data_block);
    }

    if (STR_ISTARTSWITH(subset.function, "count")) {        // Single scalar result
        if (apply_count(subset, data_block) != 0) {
            UDA_DIAG_THROW_ERROR(diag, 999, "Function count: the data have no such dimension, or the argument is incomplete or not a number");
        }
        return 0;
    }

    if (STR_ISTARTSWITH(subset.function, "abs")) {            // Absolute value
        switch (data_block->data_type) {
            case UDA_TYPE_UNSIGNED_CHAR:
            case UDA_TYPE_UNSIGNED_SHORT:
            case UDA_TYPE_UNSIGNED_INT:
            case UDA_TYPE_UNSIGNED_LONG:
            case UDA_TYPE_UNSIGNED_LONG64:
                return 0;       // never negative
            default:
                THROW_IF_NOT_FLOATING_POINT(diag, data_block)
                return apply_abs(subset, data_block);
        }
    }

    if (STR_ISTARTSWITH(subset.function, "const")) {        // Constant value substitution
        return apply_const(diag, subset, data_block);
    }

    if (STR_ISTARTSWITH(subset.function, "order")) {        // Identify the Time dimension order
        return apply_order(diag, subset, data_block);
    }

    if (STR_ISTARTSWITH(subset.function, "rotateRZ")) {        // Rotate R,Z coordinates in rank 3 array
        return apply_rotate_rz(diag, subset, data_block);
    }

    UDA_DIAG_THROW_ERROR(diag, 999, "Unknown function");
}

int udaServerSubsetData(const UDA_DIAGNOSTICS* diag, DATA_BLOCK* data_block, const ACTION& action, LOGMALLOCLIST* logmalloclist)
{
    udaPrintAction(diag, action);
    udaPrintDataBlock(diag, *data_block);

    //-----------------------------------------------------------------------------------------------------------------------
    // How many sets of sub-setting operations?

    int n_subsets = number_of_subsetting_operations(&action);

    //-----------------------------------------------------------------------------------------------------------------------
    // Check Rank

    if (n_subsets > 0 && data_block->rank > 0 && data_block->dims == nullptr) {
        UDA_DIAG_THROW_ERROR(diag, 999, "Unable to subset the result: the data source returned it without its dimensions");
    }

    if (data_block->rank > 2 &&
        !(action.actionType == UDA_SUBSET_TYPE && !strncasecmp(action.subset.function, "rotateRZ", 8))) {
        UDA_DIAG_THROW_ERROR(diag, 9999, "Not Configured to Subset Data with Rank Higher than 2");
    }

    //-----------------------------------------------------------------------------------------------------------------------
    // Process all sets of sub-setting operations

    for (int i = 0; i < n_subsets; i++) {                        // the number of sets of Subset Operations
        SUBSET subset;
        if (action.actionType == UDA_COMPOSITE_TYPE) {
            subset = action.composite.subsets[i];                // the set of Subset Operations
        } else {
            if (action.actionType == UDA_SERVER_SIDE_TYPE) {
                subset = action.serverside.subsets[i];
            } else {
                if (action.actionType == UDA_SUBSET_TYPE) {
                    subset = action.subset;
                }
            }
        }

        int rc = process_subset_operation(diag, i, subset, data_block, logmalloclist);
        if (rc != 0) {
            return rc;
        }

        //-------------------------------------------------------------------------------------------------------------
        // Reform the Data if requested
        if (subset.reform) {
            reform_data(diag, data_block);
        }

        //-------------------------------------------------------------------------------------------------------------
        // Apply simple functions to the subset data: XML syntax function="name(dim_id=9)"
        if (subset.function[0] != '\0') {
            if (int function_err = apply_functions(diag, subset, data_block)) {
                return function_err;
            }
        }

        //-------------------------------------------------------------------------------------------------------------
        // Explicitly set the order of the time dimension if not possible via the other options
        if (subset.order >= 0) {
            data_block->order = subset.order;
        }
    }

    return 0;
}






//----------------------------------------------------------------------------------------------------------------------
// Identify the Index Range satisfying a small set of conditional operators

template <typename T>
struct EpsilonSelector
{
    static T Epsilon;
};

template <typename T>
T EpsilonSelector<T>::Epsilon = (T)0;

template <>
double EpsilonSelector<double>::Epsilon = DBL_EPSILON;

template <>
float EpsilonSelector<float>::Epsilon = FLT_EPSILON;

namespace uda {

template<typename T, std::enable_if_t<std::is_integral<T>::value && std::is_signed<T>::value, bool> = true>
T abs(T in) {
    return in < 0 ? -in : in;
}

template<typename T, std::enable_if_t<std::is_integral<T>::value && !std::is_signed<T>::value, bool> = true>
T abs(T in) {
    return in;
}

float abs(float in) {
    return fabsf(in);
}

double abs(double in) {
    return fabs(in);
}

}

template <typename T>
int get_subset_indices_for_type(const std::string& operation, DIMS* dim, double value, unsigned int* subset_indices)
{
    int count = 0;

    T* p = (T*)dim->dim;
    std::string op_lower = boost::to_lower_copy(operation);

    if (dim->dim_n <= 0) {
        return 0;
    }

    // Compare in double so that unsigned dimensions do not wrap and integer dimensions do not truncate the
    // bound (e.g. "= 2.5" matches nothing on an integer dimension and ">= 2.5" excludes 2). Single precision
    // dimensions compare against the bound as a float, so that "= 0.1" still matches 0.1f.
    // Note: 64-bit integer coordinates above 2^53 lose precision when compared as doubles.
    double bound = value;
    if (std::is_same<T, float>::value && std::fabs(value) <= (double)FLT_MAX) {
        bound = (double)(float)value;
    }

    if (op_lower == "eq" || operation[0] == '=' || operation == "~=") {
        for (int k = 0; k < dim->dim_n; k++) {
            if (static_cast<double>(p[k]) == bound) {
                subset_indices[count++] = k;
            }
        }
        if (count == 0 && operation == "~=") {
            for (int k = 0; k < dim->dim_n; k++) {
                if (std::fabs(static_cast<double>(p[k]) - value) <= static_cast<double>(EpsilonSelector<T>::Epsilon)) {
                    subset_indices[count++] = k;
                }
            }
            if (count == 0) {
                int index = 0;
                double delta;
                double minvalue = std::fabs(value - static_cast<double>(p[0]));
                for (int k = 0; k < dim->dim_n; k++) {
                    delta = std::fabs(value - static_cast<double>(p[k]));
                    if (delta < minvalue) {                        // Look for the Single Nearest Value
                        minvalue = delta;
                        index = k;
                    }
                }
                if (index >= 0) {
                    count = 1;
                    subset_indices[0] = index;

                    if (index == 0 ||
                        index == dim->dim_n - 1) {                // Check not an end point by default
                        if (dim->dim_n > 1) {
                            if (index == 0) {
                                delta = std::fabs(static_cast<double>(p[1]) - static_cast<double>(p[0]));
                            } else {
                                delta = std::fabs(static_cast<double>(p[dim->dim_n - 1]) - static_cast<double>(p[dim->dim_n - 2]));
                            }
                            if (std::fabs(value - static_cast<double>(p[index])) > delta) count = 0;    // Suspect match!
                        }
                    }
                }
            }
        }
    } else {
        if (op_lower == "lt" || operation == "<") {
            for (int k = 0; k < dim->dim_n; k++) {
                if (static_cast<double>(p[k]) < bound) {
                    subset_indices[count++] = k;
                }
            }
        } else if (op_lower == "gt" || operation == ">") {
            for (int k = 0; k < dim->dim_n; k++) {
                if (static_cast<double>(p[k]) > bound) {
                    subset_indices[count++] = k;
                }
            }
        } else if (op_lower == "le" || operation == "<=") {
            for (int k = 0; k < dim->dim_n; k++) {
                if (static_cast<double>(p[k]) <= bound) {
                    subset_indices[count++] = k;
                }
            }
        } else if (op_lower == "ge" || operation == ">=") {
            for (int k = 0; k < dim->dim_n; k++) {
                if (static_cast<double>(p[k]) >= bound) {
                    subset_indices[count++] = k;
                }
            }
        } else if (op_lower == "ne" || operation == "!=" || operation == "!~=") {
            if (!boost::starts_with(operation, "!~=")) {
                // "!=" and "ne" drop every exact match
                for (int k = 0; k < dim->dim_n; k++) {
                    if (static_cast<double>(p[k]) != bound) {
                        subset_indices[count++] = k;
                    }
                }
            } else {
                // "!~=" drops the single nearest value
                int index = 0;
                double delta, minvalue = std::fabs(value - static_cast<double>(p[0]));
                for (int k = 0; k < dim->dim_n; k++) {
                    delta = std::fabs(value - static_cast<double>(p[k]));
                    if (delta < minvalue) {                        // Look for the Single Nearest Value
                        minvalue = delta;
                        index = k;
                    }
                }
                for (int k = 0; k < dim->dim_n; k++) {
                    if (k != index) {
                        subset_indices[count++] = k;
                    }            // Drop the single nearest value
                }
                if (index == 0 || index == dim->dim_n - 1) {
                    // Check not an end point by default
                    if (dim->dim_n > 1) {
                        if (index == 0) {
                            delta = std::fabs(static_cast<double>(p[1]) - static_cast<double>(p[0]));
                        } else {
                            delta = std::fabs(static_cast<double>(p[dim->dim_n - 1]) - static_cast<double>(p[dim->dim_n - 2]));
                        }
                        if (std::fabs(value - static_cast<double>(p[index])) > delta) {
                            count = 0;
                        }    // Suspect match!
                    }
                }
            }
        }
    }

    return count;
}


int get_subset_indices(const std::string& operation, DIMS* dim, double value, unsigned int* subset_indices)
{
    int count = 0;

    // Scan the Array applying the Operation

    switch (dim->data_type) {
        case UDA_TYPE_DOUBLE:
            return get_subset_indices_for_type<double>(operation, dim, value, subset_indices);
        case UDA_TYPE_FLOAT:
            return get_subset_indices_for_type<float>(operation, dim, value, subset_indices);
        case UDA_TYPE_INT:
            return get_subset_indices_for_type<int>(operation, dim, value, subset_indices);
        case UDA_TYPE_SHORT:
            return get_subset_indices_for_type<short>(operation, dim, value, subset_indices);
        case UDA_TYPE_LONG:
            return get_subset_indices_for_type<long>(operation, dim, value, subset_indices);
        case UDA_TYPE_LONG64:
            return get_subset_indices_for_type<int64_t>(operation, dim, value, subset_indices);
        case UDA_TYPE_UNSIGNED_INT:
            return get_subset_indices_for_type<unsigned int>(operation, dim, value, subset_indices);
        case UDA_TYPE_UNSIGNED_SHORT:
            return get_subset_indices_for_type<unsigned short>(operation, dim, value, subset_indices);
        case UDA_TYPE_UNSIGNED_LONG:
            return get_subset_indices_for_type<unsigned long>(operation, dim, value, subset_indices);
        case UDA_TYPE_UNSIGNED_LONG64:
            return get_subset_indices_for_type<uint64_t>(operation, dim, value, subset_indices);
    }

    return count;
}


template <typename T>
int apply_sub_setting_for_type(const UDA_DIAGNOSTICS* diag, DIMS* dims, int rank, int dim_id,
                      const char* data, int ndata, int data_type, int not_operation,
                      int start, int end, int start1, int end1, int stride, int* n, void** new_data)
{
    // Allocate heap for the reshaped array

    T* p = nullptr;
    if ((p = (T*)malloc((ndata > 0 ? ndata : 1) * sizeof(T))) == nullptr) {
        UDA_DIAG_THROW_ERROR(diag, 9999, "Unable to Allocate Heap memory");
    }

    auto dp = (T*)data;        // the Originating Data Array

    // Reshape

    switch (rank) {
        case 1: {
            int k = 0;
            if (stride > 0) {
                for (long long i = start; i < end; i += stride) {
                    p[k++] = dp[i];
                }
                if (not_operation) {
                    for (long long i = start1; i < end1; i += stride) {
                        p[k++] = dp[i];
                    }
                }
            } else {
                if (not_operation) {
                    for (long long i = end1 - 1; i >= start1; i += stride) {
                        p[k++] = dp[i];
                    }
                }
                for (long long i = end - 1; i >= start; i += stride) {
                    p[k++] = dp[i];
                }
            }
            *n = k;
            *new_data = (void*)p;
            break;
        }

        case 2: {

            // Original Data

            int rows = dims[1].dim_n;
            int columns = dims[0].dim_n;
            auto dpa = (T**)malloc(rows * sizeof(T*));
            for (int j = 0; j < rows; j++) {
                dpa[j] = &dp[j * columns];
            }

            // Array for Reshaped Data

            int new_rows = 0;
            int new_cols = 0;

            if (dim_id == 0) {
                new_rows = dims[1].dim_n;
                new_cols = subset_count(start, end, stride);
                if (not_operation) new_cols += subset_count(start1, end1, stride);
            } else {
                new_cols = dims[0].dim_n;
                new_rows = subset_count(start, end, stride);
                if (not_operation) new_rows += subset_count(start1, end1, stride);
            }

            auto pa = (T**)malloc(new_rows * sizeof(T*));
            for (int j = 0; j < new_rows; j++) {
                pa[j] = &p[j * new_cols];
            }

            // Reshape the Data

            int count = 0;

            if (dim_id == 0) {
                for (int j = 0; j < rows; j++) {
                    int k = 0;
                    if (stride > 0) {
                        for (long long i = start; i < end; i += stride) {
                            pa[j][k++] = dpa[j][i];
                            count++;
                        }
                        if (not_operation) {
                            for (long long i = start1; i < end1; i += stride) {
                                pa[j][k++] = dpa[j][i];
                                count++;
                            }
                        }
                    } else {
                        if (not_operation) {
                            for (long long i = end1 - 1; i >= start1; i += stride) {
                                pa[j][k++] = dpa[j][i];
                                count++;
                            }
                        }
                        for (long long i = end - 1; i >= start; i += stride) {
                            pa[j][k++] = dpa[j][i];
                            count++;
                        }
                    }
                }
            } else {
                int k = 0;
                if (stride > 0) {
                    for (long long j = start; j < end; j += stride) {
                        for (int i = 0; i < columns; i++) {
                            pa[k][i] = dpa[j][i];
                            count++;
                        }
                        k++;
                    }
                    if (not_operation) {
                        for (long long j = start1; j < end1; j += stride) {
                            for (int i = 0; i < columns; i++) {
                                pa[k][i] = dpa[j][i];
                                count++;
                            }
                            k++;
                        }
                    }
                } else {
                    if (not_operation) {
                        for (long long j = end1 - 1; j >= start1; j += stride) {
                            for (int i = 0; i < columns; i++) {
                                pa[k][i] = dpa[j][i];
                                count++;
                            }
                            k++;
                        }
                    }
                    for (long long j = end - 1; j >= start; j += stride) {
                        for (int i = 0; i < columns; i++) {
                            pa[k][i] = dpa[j][i];
                            count++;
                        }
                        k++;
                    }
                }
            }

            free(dpa);
            free(pa);
            *new_data = (void*)p;
            *n = count;
            break;
        }

        default:
            free(p);
            UDA_DIAG_THROW_ERROR(diag, 9999, "Sub-setting data is only supported for rank 1 and 2 arrays");
    }

    return 0;
}

int apply_sub_setting(const UDA_DIAGNOSTICS* diag, DIMS* dims, int rank, int dim_id,
                        char* data, int ndata, int data_type, int not_operation,
                        int start, int end, int start1, int end1, int stride, int* n, void** new_data)
{
    UDA_DIAG_LOG(diag, UDA_LOG_DEBUG, "Data Type: %d    Rank: %d\n", data_type, rank);

    *n = 0;

    switch (data_type) {
        case UDA_TYPE_FLOAT:
            return apply_sub_setting_for_type<float>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_DOUBLE:
            return apply_sub_setting_for_type<double>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_INT:
            return apply_sub_setting_for_type<int>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_SHORT:
            return apply_sub_setting_for_type<short>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_LONG:
            return apply_sub_setting_for_type<long>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_LONG64:
            return apply_sub_setting_for_type<int64_t>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_UNSIGNED_INT:
            return apply_sub_setting_for_type<unsigned int>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_UNSIGNED_SHORT:
            return apply_sub_setting_for_type<unsigned short>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_UNSIGNED_LONG:
            return apply_sub_setting_for_type<unsigned long>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        case UDA_TYPE_UNSIGNED_LONG64:
            return apply_sub_setting_for_type<uint64_t>(diag, dims, rank, dim_id, data, ndata, data_type, not_operation, start, end, start1, end1, stride, n, new_data);
            break;
        default:
            UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "Invalid data type for sub-setting operation!\n");
            UDA_DIAG_LOG(diag, UDA_LOG_ERROR, "Data Type: %d    Rank: %d\n", data_type, rank);
            UDA_DIAG_THROW_ERROR(diag, 9999, "Invalid data type for sub-setting operation!");
    }

    return 0;
}

#ifndef UDA_COMMON_BUILD

// Legacy form: report through this library's own error stack and logger
int serverSubsetData(DATA_BLOCK* data_block, const ACTION& action, LOGMALLOCLIST* logmalloclist)
{
    UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    return udaServerSubsetData(&diag, data_block, action, logmalloclist);
}

#endif // UDA_COMMON_BUILD
