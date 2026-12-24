#include "readXDRFile.h"

#include <cstdlib>
#include <cerrno>
#include <logging/logging.h>

#include "errorLog.h"

#ifdef SERVERBUILD
#  include <server/serverStartup.h>
#endif

#define MAXDOLOOPLIMIT 500            // ~50MB file

int sendXDRFile(XDR* xdrs, const char* xdrfile)
{

    int err = 0, rc = 1, nchar, bufsize, count;
    FILE* fh;
    char* bp = nullptr;

    //----------------------------------------------------------------------
    // Open the File as a Binary Stream

    errno = 0;
    fh = fopen(xdrfile, "rb");

    if (fh == nullptr || errno != 0 || ferror(fh)) {
        err = 999;
        if (errno != 0) {
            addIdamError(UDA_SYSTEM_ERROR_TYPE, "sendXDRFile", errno, "");
        }
        addIdamError(UDA_CODE_ERROR_TYPE, "sendXDRFile", err, "Unable to Open the XDR File for Read Access");
        if (fh != nullptr) {
            fclose(fh);
        }
        return err;
    }

    UDA_LOG(UDA_LOG_DEBUG, "reading temporary XDR file %s\n", xdrfile);

    //----------------------------------------------------------------------
    // Error Trap Loop

    do {

        //----------------------------------------------------------------------
        // Read File and write to xdr data stream

        nchar = 0;
        bufsize = 100 * 1024;
        rc = 1;
        count = 0;

        if ((bp = (char*)malloc(bufsize * sizeof(char))) == nullptr) {
            err = 999;
            addIdamError(UDA_CODE_ERROR_TYPE, "sendXDRFile", err,
                         "Unable to Allocate Heap Memory for the XDR File");
            bufsize = 0;
            rc = xdr_int(xdrs, &bufsize);
            break;
        }

        rc = xdr_int(xdrs, &bufsize);    // Send Server buffer size, e.g., 100k bytes

        UDA_LOG(UDA_LOG_DEBUG, "Buffer size %d\n", bufsize);

        // An empty block ends the file for the receiver, so only the one below is sent: a second one, as for a file of a
        // whole number of blocks, would be read as the start of the next message
        while ((nchar = (int)fread(bp, sizeof(char), bufsize, fh)) > 0) {
            rc = rc && xdr_int(xdrs, &nchar);                // Number of Bytes to send

            UDA_LOG(UDA_LOG_DEBUG, "File block size %d\n", nchar);

            rc = rc && xdr_vector(xdrs, (char*)bp, nchar, sizeof(char), (xdrproc_t)xdr_char); // Send the bytes
            rc = rc && xdrrec_endofrecord(xdrs, 1);

            count = count + nchar;
        }

        if (ferror(fh)) {
            err = 999;
            addIdamError(UDA_CODE_ERROR_TYPE, "sendXDRFile", err, "Unable to Read the XDR File");
        }

        UDA_LOG(UDA_LOG_DEBUG, "Total File size %d\n", count);

    } while (0);

    // No more bytes to send. After a read error the file is not whole: every version refuses a block larger than the buffer
    nchar = ferror(fh) ? bufsize + 1 : 0;
    rc = rc && xdr_int(xdrs, &nchar);
    rc = rc && xdrrec_endofrecord(xdrs, 1);

    // *** Send count to client as a check all data received
    // *** Send hash sum to client as a test data is accurate - another reason to use files and cache rather than a data stream

    //----------------------------------------------------------------------
    // Housekeeping

    fclose(fh);        // Close the File
    free(bp);

    return err;
}

int receiveXDRFile(XDR* xdrs, const char* xdrfile)
{
    int err = 0, rc = 1, nchar, bufsize, count, doLoopLimit = 0;
    FILE* fh;
    char* bp = nullptr;

    //----------------------------------------------------------------------
    // Open the File as a Binary Stream

    errno = 0;
    fh = fopen(xdrfile, "wb");

    if (fh == nullptr || errno != 0 || ferror(fh)) {
        err = 999;
        if (errno != 0) addIdamError(UDA_SYSTEM_ERROR_TYPE, "receiveXDRFile", errno, "");
        addIdamError(UDA_CODE_ERROR_TYPE, "receiveXDRFile", err,
                     "Unable to Open the XDR File for Write Access");
        if (fh != nullptr) fclose(fh);
        return err;
    }

    UDA_LOG(UDA_LOG_DEBUG, "receiveXDRFile: writing temporary XDR file %s\n", xdrfile);

    //----------------------------------------------------------------------
    // Error Trap Loop

    do {

        //----------------------------------------------------------------------
        // Read xdr data stream and write file

        nchar = 0;

        bufsize = 0;
        rc = xdrrec_skiprecord(xdrs);
        rc = rc && xdr_int(xdrs, &bufsize);    // Server buffer size, e.g., 100k bytes

        UDA_LOG(UDA_LOG_DEBUG, "receiveXDRFile: Buffer size %d\n", bufsize);

        if (bufsize <= 0 || bufsize > 100 * 1024) {
            err = 999;
            addIdamError(UDA_CODE_ERROR_TYPE, "receiveXDRFile", err, "Zero buffer size: Server failure");
            break;
        }

        if ((bp = (char*)malloc(bufsize * sizeof(char))) == nullptr) {
            err = 999;
            addIdamError(UDA_CODE_ERROR_TYPE, "receiveXDRFile", err,
                         "Unable to Allocate Heap Memory for the XDR File");
            break;
        }

        count = 0;

        do {
            nchar = 0;

            if (doLoopLimit > 0) rc = rc && xdrrec_skiprecord(xdrs);

            rc = rc && xdr_int(xdrs, &nchar);                // How many bytes to receive?

            UDA_LOG(UDA_LOG_DEBUG, "receiveXDRFile: [%d] File block size %d\n", doLoopLimit, nchar);

            if (nchar < 0 || nchar > bufsize) {
                err = 999;
                addIdamError(UDA_CODE_ERROR_TYPE, "receiveXDRFile", err,
                             "File block size inconsistent with buffer size");
                break;
            }

            if (nchar > 0) {
                rc = rc && xdr_vector(xdrs, (char*)bp, nchar, sizeof(char), (xdrproc_t)xdr_char); //Bytes
                if (rc && fwrite(bp, sizeof(char), nchar, fh) != (size_t)nchar) {
                    err = 999;
                    addIdamError(UDA_SYSTEM_ERROR_TYPE, "receiveXDRFile", errno, "Unable to write the XDR File");
                    break;
                }
                count = count + nchar;
            }

            if (!rc) {
                err = 999;
                addIdamError(UDA_CODE_ERROR_TYPE, "receiveXDRFile", err, "The XDR File was not received whole");
                break;
            }
        } while (nchar > 0 && doLoopLimit++ < MAXDOLOOPLIMIT);

        if (err != 0) break;

        if (nchar > 0) {    // stopped before the empty block that ends the file
            err = 999;
            addIdamError(UDA_CODE_ERROR_TYPE, "receiveXDRFile", err,
                         "Maximum XDR file size reached: ~50MBytes");
            break;
        }

        // *** Read count from server to check all data received
        // *** Read hash sum from server to test data is accurate - another reason to use files and cache rather than
        // a data stream

        UDA_LOG(UDA_LOG_DEBUG, "receiveXDRFile: Total File size %d\n", count);

    } while (0);

    //----------------------------------------------------------------------
    // Housekeeping

    if (fclose(fh) != 0 && err == 0) {        // Close the File
        err = 999;
        addIdamError(UDA_SYSTEM_ERROR_TYPE, "receiveXDRFile", errno, "Unable to write the XDR File");
    }
    free(bp);

    if (err != 0) remove(xdrfile);    // a part of the data is of no use

    return err;
}

