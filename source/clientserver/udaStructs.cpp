#include "udaStructs.h"

#include <logging/logging.h>
#include <clientserver/makeRequestBlock.h>

#include <structures/sizeUserDefinedData.h>

#include "makeRequestBlock.h"
#include "udaTypes.h"

void freePutDataBlockList(PUTDATA_BLOCK_LIST* putDataBlockList)
{
    if (putDataBlockList->putDataBlock != nullptr && putDataBlockList->blockListSize > 0) {
        free(putDataBlockList->putDataBlock);
    }
//    initPutDataBlockList(putDataBlockList);
}

void freeRequestData(REQUEST_DATA* request_data)
{
    freeNameValueList(&request_data->nameValueList);
    freePutDataBlockList(&request_data->putDataBlockList);
}

void freeRequestBlock(REQUEST_BLOCK* request_block)
{
    if(request_block == nullptr) {
        return;
    }
    if (request_block->requests != nullptr) {
        for (int i = 0; i < request_block->num_requests; i++) {
            freeRequestData(&request_block->requests[i]);
        }
        free(request_block->requests);
        request_block->requests = nullptr;
    }
    request_block->num_requests = 0;
}

void freeClientPutDataBlockList(PUTDATA_BLOCK_LIST* putDataBlockList)
{
    freePutDataBlockList(putDataBlockList);
}

void freeDataBlock(DATA_BLOCK* data_block)
{
    // Free Heap Memory & Zero all Integer values

    void* cptr;
    DIMS* ddims;
    unsigned int rank;

    UDA_LOG(UDA_LOG_DEBUG, "Enter\n");

    if (data_block != nullptr) {

        UDA_LOG(UDA_LOG_DEBUG, "Opaque Data\n");

        switch (data_block->opaque_type) {
            case UDA_OPAQUE_TYPE_XML_DOCUMENT: {
                if (data_block->opaque_block != nullptr) free(data_block->opaque_block);
                data_block->opaque_count = 0;
                data_block->opaque_block = nullptr;
                break;
            }

            case UDA_OPAQUE_TYPE_STRUCTURES: {
                if (data_block->opaque_block != nullptr) {
//                    if (logmalloclist != nullptr) {
//                        freeMallocLogList(logmalloclist);
//                        free(logmalloclist);
//                        logmalloclist = nullptr;
//                    }

                    data_block->opaque_count = 0;
                    data_block->opaque_block = nullptr;
                    data_block->data_type = UDA_TYPE_UNKNOWN;
                    data_block->opaque_type = UDA_OPAQUE_TYPE_UNKNOWN;

                    data_block->data = nullptr;        // Added to Malloc Log List for freeing
                }
                break;
            }

            case UDA_OPAQUE_TYPE_XDRFILE: {
                if (data_block->opaque_block != nullptr) {
                    free(data_block->opaque_block);
                }
                data_block->opaque_count = 0;
                data_block->opaque_block = nullptr;
                data_block->data_type = UDA_TYPE_UNKNOWN;
                data_block->opaque_type = UDA_OPAQUE_TYPE_UNKNOWN;
                data_block->data = nullptr;
                break;
            }

            case UDA_OPAQUE_TYPE_XDROBJECT: {
                if (data_block->opaque_block != nullptr) {
                    free(data_block->opaque_block);
                }
                data_block->opaque_count = 0;
                data_block->opaque_block = nullptr;
                data_block->data_type = UDA_TYPE_UNKNOWN;
                data_block->opaque_type = UDA_OPAQUE_TYPE_UNKNOWN;
                data_block->data = nullptr;
                break;
            }

            default:
                break;
        }

        UDA_LOG(UDA_LOG_DEBUG, "freeing Data\n");

        rank = data_block->rank;
        ddims = data_block->dims;

        if ((cptr = (void*)data_block->data) != nullptr) free(cptr);
        if ((cptr = (void*)data_block->errhi) != nullptr) free(cptr);
        if ((cptr = (void*)data_block->errlo) != nullptr) free(cptr);

        data_block->data = nullptr;
        data_block->errhi = nullptr;
        data_block->errlo = nullptr;

        UDA_LOG(UDA_LOG_DEBUG, "freeing Dimensions - Rank = %d \n", rank);
        UDA_LOG(UDA_LOG_DEBUG, "Dim Structure Location %p \n", ddims);

        if (ddims != nullptr) {
            for (unsigned int i = 0; i < rank; i++) {

                UDA_LOG(UDA_LOG_DEBUG, "Dimension[%d] \n", i);
                UDA_LOG(UDA_LOG_DEBUG, "Dimension Data \n");

                if ((cptr = (void*)ddims[i].dim) != nullptr) free(cptr);

                UDA_LOG(UDA_LOG_DEBUG, "Dimension Error Hi \n");

                if ((cptr = (void*)ddims[i].errhi) != nullptr) free(cptr);

                UDA_LOG(UDA_LOG_DEBUG, "Dimension Error Lo \n");

                if ((cptr = (void*)ddims[i].errlo) != nullptr) free(cptr);

                UDA_LOG(UDA_LOG_DEBUG, "Dimension Sams \n");

                if ((cptr = (void*)ddims[i].sams) != nullptr) free(cptr);

                UDA_LOG(UDA_LOG_DEBUG, "Dimension offs \n");

                if ((cptr = (void*)ddims[i].offs) != nullptr) free(cptr);

                UDA_LOG(UDA_LOG_DEBUG, "Dimension ints \n");

                if ((cptr = (void*)ddims[i].ints) != nullptr) free(cptr);

                data_block->dims[i].dim = nullptr;
                data_block->dims[i].errhi = nullptr;
                data_block->dims[i].errlo = nullptr;
                data_block->dims[i].sams = nullptr;
                data_block->dims[i].offs = nullptr;
                data_block->dims[i].ints = nullptr;
            }

            UDA_LOG(UDA_LOG_DEBUG, "Dimension Array \n");

            free(ddims);
            data_block->dims = nullptr;
        }

        data_block->handle = 0;
        data_block->errcode = 0;
        data_block->rank = 0;
        data_block->order = 0;
        data_block->data_type = UDA_TYPE_UNKNOWN;
        data_block->error_type = UDA_TYPE_UNKNOWN;
        data_block->data_n = 0;
        data_block->error_param_n = 0;

    }

    UDA_LOG(UDA_LOG_DEBUG, "Exit\n");
}

void freeDataBlockList(DATA_BLOCK_LIST* data_block_list)
{
    for (int i = 0; i < data_block_list->count; ++i) {
        freeDataBlock(&data_block_list->data[i]);
    }
    free(data_block_list->data);
    data_block_list->count = 0;
    data_block_list->data = nullptr;
}

// Free Heap Memory & Zero all Integer values
void freeReducedDataBlock(DATA_BLOCK* data_block)
{
#ifdef FATCLIENT
    if(data_block == nullptr) return;
    if(data_block->opaque_type != UDA_OPAQUE_TYPE_STRUCTURES) return;
    if(data_block->opaque_block == nullptr) return;

//    if(logmalloclist != nullptr) {
//        freeMallocLogList(logmalloclist);
//        free((void *)logmalloclist);
//        logmalloclist = nullptr;
//    }

    data_block->opaque_count = 0;
    data_block->opaque_block = nullptr;
    data_block->data_type    = UDA_TYPE_UNKNOWN;
    data_block->opaque_type  = UDA_OPAQUE_TYPE_UNKNOWN;

    data_block->data         = nullptr;        // Added to Malloc Log List for freeing
    return;
#endif
}

unsigned int countDataBlockListSize(const DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block)
{
    return countDataBlockListSize2(data_block_list, client_block, nullptr, nullptr);
}

unsigned int countDataBlockListSize2(const DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block,
                                     LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist)
{
    unsigned long long total = 0;
    for (int i = 0; i < data_block_list->count; ++i) {
        total += countDataBlockSize64(&data_block_list->data[i], client_block, logmalloclist, userdefinedtypelist);
    }
    return uda_saturate_uint(total);
}

unsigned int countDataBlockSize2(const DATA_BLOCK* data_block, CLIENT_BLOCK* client_block,
                                 LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist)
{
    return uda_saturate_uint(countDataBlockSize64(data_block, client_block, logmalloclist, userdefinedtypelist));
}

unsigned int countDataBlockSize(const DATA_BLOCK* data_block, CLIENT_BLOCK* client_block)
{
    return uda_saturate_uint(countDataBlockSize64(data_block, client_block, nullptr, nullptr));
}

unsigned long long countDataBlockSize64(const DATA_BLOCK* data_block, CLIENT_BLOCK* client_block,
                                        LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist)
{
    // All arithmetic is 64 bit: element counts times element sizes exceed 4 GiB for large reads
    typedef unsigned long long ull;
    DIMS dim;
    ull count = sizeof(DATA_BLOCK);
    const ull n = data_block->data_n > 0 ? (ull)data_block->data_n : 0;

    count += (ull)getSizeOf((UDA_TYPE)data_block->data_type) * n;

    if (data_block->error_type != UDA_TYPE_UNKNOWN) {
        count += (ull)getSizeOf((UDA_TYPE)data_block->error_type) * n;
    }
    if (data_block->errasymmetry) {
        count += (ull)getSizeOf((UDA_TYPE)data_block->error_type) * n;
    }

    if (data_block->rank > 0) {
        for (unsigned int k = 0; k < data_block->rank; k++) {
            count += sizeof(DIMS);
            dim = data_block->dims[k];
            const ull dim_n = dim.dim_n > 0 ? (ull)dim.dim_n : 0;
            if (!dim.compressed) {
                count += (ull)getSizeOf((UDA_TYPE)dim.data_type) * dim_n;
                ull factor = dim.errasymmetry ? 2 : 1;
                if (dim.error_type != UDA_TYPE_UNKNOWN) {
                    count += factor * (ull)getSizeOf((UDA_TYPE)dim.error_type) * dim_n;
                }
            } else {
                switch (dim.method) {
                    case 0:
                        count += 2 * sizeof(double);
                        break;
                    case 1:
                        for (unsigned int i = 0; i < dim.udoms; i++) {
                            const long sams = *((long*)dim.sams + i);
                            count += (sams > 0 ? (ull)sams : 0ull) * getSizeOf((UDA_TYPE)dim.data_type);
                        }
                        break;
                    case 2:
                    case 3:
                        count += (ull)dim.udoms * getSizeOf((UDA_TYPE)dim.data_type);
                        break;
                }
            }
        }
    }

    if (client_block->get_meta) {
        count += sizeof(DATA_SYSTEM) + sizeof(SYSTEM_CONFIG) + sizeof(DATA_SOURCE) + sizeof(SIGNAL) +
                 sizeof(SIGNAL_DESC);
    }

    // Structured data: data_type is UDA_TYPE_COMPOUND, which has no atomic size, so the payload is not included above
    if (data_block->opaque_type == UDA_OPAQUE_TYPE_STRUCTURES && data_block->opaque_block != nullptr) {
        count += udaSizeOfUserDefinedData(logmalloclist, userdefinedtypelist,
                                          (USERDEFINEDTYPE*)data_block->opaque_block, data_block->data,
                                          data_block->data_n);
    }

    return count;
}
