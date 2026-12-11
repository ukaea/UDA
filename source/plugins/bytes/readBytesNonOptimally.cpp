/*---------------------------------------------------------------
* UDA Plugin data Reader to Access Files as a Block of Bytes without Interpretation
*
* Input Arguments:    DATA_SOURCE data_source
*            SIGNAL_DESC signal_desc
*
* Returns:        readBytes    0 if read was successful
*                    otherwise an Error Code is returned
*            DATA_BLOCK    Structure with Data from the target File
*
* Calls        freeDataBlock    to free Heap memory if an Error Occurs
*
* Notes:     All memory required to hold data is allocated dynamically
*        in heap storage. Pointers to these areas of memory are held
*        by the passed DATA_BLOCK structure. Local memory allocations
*        are freed on exit. However, the blocks reserved for data are
*        not and MUST BE FREED by the calling routine.
**
* ToDo:
*
*-----------------------------------------------------------------------------*/
#include "readBytesNonOptimally.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>

#include <plugins/udaPlugin.h>
#include <clientserver/errorLog.h>
#include <clientserver/stringUtils.h>
#include <plugins/bytes/md5Sum.h>
#include <clientserver/udaTypes.h>
#include <clientserver/initStructs.h>

#define BYTE_FILE_DOES_NOT_EXIST      100001
#define BYTE_FILE_ATTRIBUTE_ERROR     100002
#define BYTE_FILE_IS_NOT_REGULAR      100003
#define BYTE_FILE_OPEN_ERROR          100004
#define BYTE_FILE_HEAP_ERROR          100005
#define BYTE_FILE_MD5_ERROR           100006
#define BYTE_FILE_MD5DIFF             100007
#define BYTE_FILE_READ_ERROR          100008

int readBytes(IDAM_PLUGIN_INTERFACE* plugin_interface, FILE* fh, DATA_BLOCK* data_block, int offset, int max_bytes,
              const std::string& checksum, bool opaque)
{
    // Read File (Consider using memory mapped I/O & new type to avoid heap free at end if this is too slow!)

    // The byte count is an int throughout the data block: read at most INT_MAX bytes (or max_bytes if given)
    const int limit = max_bytes > 0 ? max_bytes : INT_MAX;
    const int chunk_size = 1024 * 1024;
    int nchar = 0;

    clearerr(fh);
    if (offset >= 0 && fseek(fh, offset, SEEK_SET) != 0) {
        udaPluginAddError(plugin_interface, UDA_SYSTEM_ERROR_TYPE, "readBytes", errno, "");
        udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, "readBytes", BYTE_FILE_READ_ERROR, "Unable to Open the File for Read Access");
        return BYTE_FILE_READ_ERROR;
    }

    char* bp = nullptr;
    while (nchar < limit) {
        const int to_read = std::min(chunk_size, limit - nchar);
        char* newp = (char*)realloc(bp, (size_t)nchar + (size_t)to_read);
        if (newp == nullptr) {
            free(bp);
            udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, "readBytes", BYTE_FILE_HEAP_ERROR,
                         "Unable to Allocate Heap Memory for the File");
            return BYTE_FILE_HEAP_ERROR;
        }
        bp = newp;

        errno = 0;
        const int n_read = (int)fread(bp + nchar, sizeof(char), (size_t)to_read, fh);
        nchar += n_read;

        // A short read is either end of file (not an error, including a file ending exactly on a chunk boundary)
        // or a stream error: only the latter is reported
        if (n_read < to_read) {
            if (ferror(fh)) {
                const int serrno = errno;
                free(bp);
                if (serrno != 0) {
                    udaPluginAddError(plugin_interface, UDA_SYSTEM_ERROR_TYPE, "readBytes", serrno, "");
                }
                udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, "readBytes", BYTE_FILE_READ_ERROR,
                             "Unable to Open the File for Read Access");
                return BYTE_FILE_READ_ERROR;
            }
            break;
        }
    }

    // No explicit limit and the count is full: the file must end here, as the data block cannot hold more
    if (max_bytes <= 0 && nchar == INT_MAX && fgetc(fh) != EOF) {
        free(bp);
        udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, "readBytes", BYTE_FILE_HEAP_ERROR,
                     "File exceeds the maximum readable size (INT_MAX bytes)");
        return BYTE_FILE_HEAP_ERROR;
    }

    data_block->data_n = nchar;
    data_block->data = bp;

    if (checksum == "md5") {
        //----------------------------------------------------------------------
        // MD5 Checksum

        char md5check[MD5_SIZE];
        md5Sum(bp, data_block->data_n, md5check);
        strcpy(data_block->data_desc, md5check);    // Pass back the Checksum to the Client

        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "File Size          : %d \n", nchar);
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "Read Checksum      : %s \n", md5check);
    }

    //----------------------------------------------------------------------
    // Fetch Dimensional Data

    data_block->rank = 1;
    data_block->dims = (DIMS*)malloc(sizeof(DIMS));
    initDimBlock(data_block->dims);

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = data_block->data_n;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    data_block->order = -1;        // No Dimensions
    if (opaque) {
        data_block->data_type = UDA_TYPE_OPAQUE; // pass as raw unmodified bytes
    } else {
        data_block->data_type = UDA_TYPE_CHAR;
    }

    return 0;
}
