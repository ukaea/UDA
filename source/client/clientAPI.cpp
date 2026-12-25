#include "clientAPI.h"

#ifdef __GNUC__
#  include <strings.h>
#elif defined(_WIN32)
#  include <string.h>
#  define strcasecmp _stricmp
#endif

#include <logging/logging.h>
#include <clientserver/initStructs.h>
#include <clientserver/errorLog.h>
#include <clientserver/udaErrors.h>

#include "localErrors.h"
#include "makeClientRequestBlock.h"
#include "startup.h"
#include "threadLock.h"
#include "udaClient.h"

namespace {

// The source argument is held in a STRING_LENGTH + 1 buffer and must fit the request's source field (at most
// STRING_LENGTH - 1 characters). A longer one is an argument error, never truncated: it names a file.
bool source_fits(size_t length)
{
    return length < STRING_LENGTH;
}

int source_too_long(const char* function)
{
    addIdamError(UDA_CODE_ERROR_TYPE, function, SOURCE_ARG_TOO_LONG, "The Data Source Argument string is too long!");
    publishLocalErrors();
    return -SOURCE_ARG_TOO_LONG;
}

} // namespace

int idamClientAPI(const char* file, const char* signal, int pass, int exp_number)
{
    const uda::client::ThreadLock thread_lock;
    REQUEST_BLOCK request_block;
    static bool reopen_logs = true;

    //-------------------------------------------------------------------------
    // Open the Logs

    CLIENT_FLAGS* client_flags = udaClientFlags();

    if (udaStartup(0, client_flags, &reopen_logs) != 0) return PROBLEM_OPENING_LOGS;

    //-------------------------------------------------------------------------
    // Initialise the Client Data Request Structure

    initRequestBlock(&request_block);

    //------------------------------------------------------------------------------
    // Build the Request Data Block (Version and API dependent)

    initUdaErrorStack(); // what this call records must not follow an earlier call's records

    // Create two regular arguments

    int err;
    char data_source[STRING_LENGTH + 1];
    if (strlen(file) == 0) {
        if (pass < 0)
            snprintf(data_source, STRING_LENGTH + 1, "%d", exp_number);
        else
            snprintf(data_source, STRING_LENGTH + 1, "%d/%d", exp_number, pass);
    } else if (source_fits(strlen(file))) {
        strcpy(data_source, file);
    } else {
        return source_too_long(__func__);
    }

    // makeClientRequestBlock() takes an array of source strings: the address of the array is not one
    const char* source = data_source;
    if ((err = makeClientRequestBlock(&signal, &source, 1, &request_block)) != 0) {
        if (udaNumErrors() == 0) {
            UDA_LOG(UDA_LOG_ERROR, "Error identifying the Data Source [%s]\n", data_source);
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, 999, "Error identifying the Data Source");
        }
        publishLocalErrors();
        freeRequestBlock(&request_block);
        return -err;
    }

    //-------------------------------------------------------------------------
    // Fetch Data
    int handle;
    err = idamClient(&request_block, &handle);
    if (err < 0) {
        handle = err;
    }
    freeRequestBlock(&request_block);

    return handle;
}

/*---------------------------------------------------------------
* Reads the Requested Data
*
* Input Arguments:    1) File Name
*            2) Signal Name
*            3) File Format
*            4) Plasma Pulse/Experiment Number
*
* Returns:
*
*--------------------------------------------------------------*/

int idamClientFileAPI(const char* file, const char* signal, const char* format)
{
    const uda::client::ThreadLock thread_lock;
    REQUEST_BLOCK request_block;
    static bool reopen_logs = true;

    //-------------------------------------------------------------------------
    // Open the Logs

    CLIENT_FLAGS* client_flags = udaClientFlags();

    if (udaStartup(0, client_flags, &reopen_logs) != 0) return PROBLEM_OPENING_LOGS;

    //-------------------------------------------------------------------------
    // Initialise the Client Data Request Structure

    initRequestBlock(&request_block);

    //------------------------------------------------------------------------------
    // Build the Request Data Block (Version and API dependent)

    initUdaErrorStack(); // what this call records must not follow an earlier call's records

    // Create two regular arguments

    int err;
    char data_source[STRING_LENGTH + 1];
    if (strlen(format) == 0) {
        if (!source_fits(strlen(file))) {
            return source_too_long(__func__);
        }
        strcpy(data_source, file);
    } else {
        if (!source_fits(strlen(format) + 2 + strlen(file))) {
            return source_too_long(__func__);
        }
        snprintf(data_source, STRING_LENGTH + 1, "%s::%s", format, file);
    }

    // makeClientRequestBlock() takes an array of source strings: the address of the array is not one
    const char* source = data_source;
    if ((err = makeClientRequestBlock(&signal, &source, 1, &request_block)) != 0) {
        if (udaNumErrors() == 0) {
            UDA_LOG(UDA_LOG_ERROR, "Error identifying the Data Source [%s]\n", data_source);
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, 999, "Error identifying the Data Source");
        }
        publishLocalErrors();
        freeRequestBlock(&request_block);
        return -err;
    }

    //-------------------------------------------------------------------------

    UDA_LOG(UDA_LOG_DEBUG, "Number of Requests: %d\n", request_block.num_requests);
    for (int i = 0; i < request_block.num_requests; ++i) {
        auto req = &request_block.requests[i];
        UDA_LOG(UDA_LOG_DEBUG, "Request %d: %d\n", i, req->request);
        UDA_LOG(UDA_LOG_DEBUG, "File:       %d\n", i, req->path);
        UDA_LOG(UDA_LOG_DEBUG, "Signal:     %d\n", i, req->signal);
    }

    //-------------------------------------------------------------------------
    // Fetch Data
    int handle;
    err = idamClient(&request_block, &handle);
    if (err < 0) {
        handle = err;
    }
    freeRequestBlock(&request_block);

    return handle;
}
