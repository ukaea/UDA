/*---------------------------------------------------------------
* Allocate Memory for the Data and Dim Blocks and Data Error Block
*
* Arguments:    DATA_BLOCK *        Data Block Structure
*
* Returns:    allocData        0 if heap allocation was successful
*        DATA_BLOCK->data    Pointer to Memory Block
*
*--------------------------------------------------------------*/

#include "allocData.h"

#include <logging/logging.h>
#include <clientserver/udaTypes.h>

#include "initStructs.h"
#include <structures/xdrReceiveChecks.h>
#include "udaErrors.h"

/**
 * Generic function to (Re)Allocate Memory for a typed Array
 * @param data_type
 * @param n_data
 * @param ap
 * @return
 */
int allocArray(int data_type, size_t n_data, char** ap)
{
    if (n_data == 0) return 0; // Insufficient Data to Allocate!

    *ap = nullptr;

    size_t data_size = getSizeOf((UDA_TYPE)data_type);
    if (data_size > 0) {
        *ap = (char*)realloc((void*)*ap, n_data * data_size);
    } else if (data_type != UDA_TYPE_COMPOUND) {
        return UNKNOWN_DATA_TYPE;
    }

    if (*ap == nullptr && data_type != UDA_TYPE_COMPOUND) {
        return ERROR_ALLOCATING_HEAP;
    }

    return 0;
}

/**
 * Main routine for allocating memory for Data and Errors
 * @param data_block
 * @return
 */
int allocData(DATA_BLOCK* data_block)
{
    //------------------------------------------------------------------------
    // Allocate Memory for data Dimensions

    if (data_block->rank > 0) {
        data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));
        if (data_block->dims == nullptr) {
            return ERROR_ALLOCATING_HEAP;
        }
        for (unsigned int i = 0; i < data_block->rank; i++) {
            initDimBlock(&data_block->dims[i]);
        }
    }

    //------------------------------------------------------------------------
    // Allocate Memory for data and errors

    unsigned int ndata;
    if ((ndata = (unsigned int)data_block->data_n) == 0) {
        // Insufficient Data to Allocate!
        return 1;
    }

    char* db = nullptr;
    char* ebh = nullptr;
    char* ebl = nullptr;

    size_t data_size = getSizeOf((UDA_TYPE)data_block->data_type);
    if (data_size > 0) {
        db = (char*)malloc(ndata * data_size);
        if (data_block->error_type == UDA_TYPE_UNKNOWN) {
            ebh = (char*)malloc(ndata * data_size);
            if (data_block->errasymmetry) {
                ebl = (char*)malloc(ndata * data_size);
            }
        }
    } else if (data_block->data_type != UDA_TYPE_COMPOUND) {
        return UNKNOWN_DATA_TYPE;
    }

    if (db == nullptr && data_block->data_type != UDA_TYPE_COMPOUND) {
        return ERROR_ALLOCATING_HEAP;
    }

    size_t error_size = getSizeOf((UDA_TYPE)data_block->error_type);
    if (error_size > 0) {
        ebh = (char*)malloc(ndata * error_size);
        if (data_block->errasymmetry) {
            ebl = (char*)malloc(ndata * error_size);
        }
    }

    if ((ebh == nullptr || (ebl == nullptr && data_block->errasymmetry)) &&
        (data_block->error_type != UDA_TYPE_COMPOUND && data_block->error_type != UDA_TYPE_UNKNOWN)) {
        return ERROR_ALLOCATING_HEAP;
    }

    data_block->data = db;
    data_block->errhi = ebh;
    data_block->errlo = ebl;

    return 0;
}

int allocDim(DATA_BLOCK* data_block)
{
    // This routine is only called by the Client if data
    // are NOT in a compressed form, when Heap is
    // allocated by the Dimension Uncompression function.
    //
    // It may or may not be called by a Server Plugin.

    unsigned int ndata;
    char* db = nullptr;
    char* ebh = nullptr;
    char* ebl = nullptr;

    for (unsigned int i = 0; i < data_block->rank; i++) {

        ndata = (unsigned int)data_block->dims[i].dim_n;
        ebl = nullptr; // set only for a dimension with asymmetric errors

        if (ndata == 0) return 1;   // Insufficient Data to Allocate!

        size_t data_size = getSizeOf((UDA_TYPE)data_block->dims[i].data_type);

        db = (char*)malloc(ndata * data_size);

        if (data_block->dims[i].error_type == UDA_TYPE_UNKNOWN) {
            ebh = (char*)malloc(ndata * data_size);
            if (data_block->dims[i].errasymmetry) {
                ebl = (char*)malloc(ndata * data_size);
            }
        } else {
            size_t error_size = getSizeOf((UDA_TYPE)data_block->dims[i].error_type);

            ebh = (char*)malloc(ndata * error_size);
            if (data_block->dims[i].errasymmetry) {
                ebl = (char*)malloc(ndata * error_size);
            }
        }

        if (db == nullptr) return ERROR_ALLOCATING_HEAP;
        if (ebh == nullptr || (ebl == nullptr && data_block->dims[i].errasymmetry)) return ERROR_ALLOCATING_HEAP;

        data_block->dims[i].dim = db;
        data_block->dims[i].errhi = ebh;
        data_block->dims[i].errlo = ebl;

        // Allocate Heap for Compressed Dimension Domains

        if (data_block->dims[i].compressed && data_block->dims[i].method > 0) {

            data_block->dims[i].sams = nullptr;
            data_block->dims[i].offs = nullptr;
            data_block->dims[i].ints = nullptr;

            switch (data_block->dims[i].method) {
                case 1:
                    data_block->dims[i].sams = (int*)malloc(data_block->dims[i].udoms * sizeof(int));
                    data_block->dims[i].offs = (char*)malloc(data_block->dims[i].udoms * data_size);
                    data_block->dims[i].ints = (char*)malloc(data_block->dims[i].udoms * data_size);
                    break;
                case 2:
                    data_block->dims[i].offs = (char*)malloc(data_block->dims[i].udoms * data_size);
                    break;
                case 3:
                    data_block->dims[i].offs = (char*)malloc(data_size);
                    data_block->dims[i].ints = (char*)malloc(data_size);
                    break;
            }

            // The domain counts came off the wire: an allocation that fails must not be decoded into.
            const DIMS& dim = data_block->dims[i];
            // (malloc(0) may legitimately return null, so a model with no domains needs nothing.)
            const bool domains = dim.method == 3 || dim.udoms > 0;
            const bool need_sams = domains && dim.method == 1;
            const bool need_offs = domains && dim.method >= 1 && dim.method <= 3;
            const bool need_ints = domains && (dim.method == 1 || dim.method == 3);
            if ((need_sams && dim.sams == nullptr) || (need_offs && dim.offs == nullptr) ||
                (need_ints && dim.ints == nullptr)) {
                return ERROR_ALLOCATING_HEAP;
            }
        }
    }

    return 0;
}

/**
 * Main routine for allocating memory for 'PUT' Data
 * @param putData
 * @return
 */
int allocPutData(PUTDATA_BLOCK* putData)
{
    unsigned int count;
    char* db = nullptr;

    //------------------------------------------------------------------------
    // Allocate Memory for data

    if ((count = putData->count) == 0) return 1;   // Insufficient Data to Allocate!

    size_t data_size = getSizeOf((UDA_TYPE)putData->data_type);
    if (data_size > 0) {
        db = received_alloc(count, data_size, 0);
    } else {
        return UNKNOWN_DATA_TYPE;
    }

    if (db == nullptr && putData->data_type != UDA_TYPE_COMPOUND) {
        return ERROR_ALLOCATING_HEAP;
    }

    putData->data = db;

// Shape of data

    if (putData->rank > 0) {
        putData->shape = (int*)received_alloc(putData->rank, sizeof(int), 0);
        if (putData->shape == nullptr) return ERROR_ALLOCATING_HEAP;
    }

// Name of data

    if (putData->blockNameLength > 0) {
        // Two more: the decoder accepts a name one longer than its stated length, and then terminates it
        putData->blockName = received_alloc(putData->blockNameLength, sizeof(char), 2);
        if (putData->blockName == nullptr) return ERROR_ALLOCATING_HEAP;
    } else {
        putData->blockName = nullptr;
    }

    return 0;
}

void addIdamPutDataBlockList(PUTDATA_BLOCK* putDataBlock, PUTDATA_BLOCK_LIST* putDataBlockList)
{
    if (putDataBlockList->putDataBlock == nullptr ||
        putDataBlockList->blockCount + 1 >= putDataBlockList->blockListSize) {
        size_t bytes = 0;
        if (!received_bytes(static_cast<long long>(putDataBlockList->blockListSize) + GROWPUTDATABLOCKLIST,
                            sizeof(PUTDATA_BLOCK), 0, &bytes)) {
            return;
        }
        auto grown = (PUTDATA_BLOCK*)realloc((void*)putDataBlockList->putDataBlock, bytes);
        if (grown == nullptr) {
            return;    // the list is as it was: the block count tells the caller
        }
        putDataBlockList->putDataBlock = grown;
        putDataBlockList->blockListSize = putDataBlockList->blockListSize + GROWPUTDATABLOCKLIST;
    }
    putDataBlockList->putDataBlock[putDataBlockList->blockCount++] = *putDataBlock;
}
