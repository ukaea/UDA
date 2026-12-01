/*---------------------------------------------------------------
* Reads the Requested Data
*
* Input Arguments:    1) Signal Name (Alias or Generic)
*            2) Data Source or Experiment Number
*
* Returns:
*
*--------------------------------------------------------------*/

#include "udaGetAPI.h"

#ifndef _WIN32
#  include <strings.h>
#endif

#include <logging/logging.h>
#include <clientserver/initStructs.h>
#include <clientserver/errorLog.h>
#include <clientserver/udaErrors.h>
#include <clientserver/printStructs.h>
#include <clientserver/stringUtils.h>

#include "makeClientRequestBlock.h"
#include "startup.h"
#include "udaClient.h"
#include "accAPI.h"
#include "getEnvironment.h"

#include <cstring>
#include <memory>
#include <vector>

#ifdef MEMDEBUG
#include <mcheck.h>
#endif

//! the principal IDAM API
/** All requests are passed via two string arguments. These take multiple forms or patterns.\n\n
Data source patterns:\n\n

<table border="1">
<tr>
<th>object</th>
<th>source</th>
</tr>
<tr>
<td>row 1, cell 1</td>
<td><b>pulse</b> - an integer plasma shot number</td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>pulse/pass</b> - include a pass or sequence number which may be text based e.g. LATEST</td>
</tr>
<tr>
<td>row 1, cell 1</td>
<td><b>DEVICE::pulse</b> - prefix the shot number with a Device Name.</td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>DEVICE::pulse/pass</b></td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>FORMAT::/path/to/my/file</b> - a private file with a specified format. The server must have read access permission.</td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>FORMAT::./path/to/my/file</b> - relative paths are resolved by the client and must be accessible on the network by the server.
FORMAT::../path/to/my/file</b></td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>FORMAT::/scratch/path/to/my/file</b> user file directories local to the client's workstation may have to be changed. This is
done automatically using the environment variables: .... </td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>FORMAT::pulse</b> FORMAT must be the default FORMAT, e.g. IDA3. The IDAM server treats this file as a private file and has
built-in rules to locate the source file within the data archive.</td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>FORMAT::/pulse</b> Treated as a private file.
<b>FORMAT::/pulse/pass</b></td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>/pulse</b> Treated as a private file with the default file FORMAT.
<b>/pulse/pass</b></td>
</tr>

<tr>
<td>row 2, cell 1</td>
<td><b>DEVICE::FORMAT::/path/to/my/file</b> The request is passed to a different data server identified by the DEVICE. There it is
treated as a private file with the default file FORMAT.
<b>/pulse/pass</b></td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>DEVICE::FORMAT::pulse</b> The request is passed to a different data server identified by the DEVICE. There it is
treated as a private file within the data archive if FORMAT is the default file FORMAT.
<b>DEVICE::FORMAT::pulse/pass</b></td>
</tr>

<tr>
<td>row 2, cell 1</td>
<td><b>DEVICE::/pulse</b> The request is passed to a different data server identified by the DEVICE. There it is
treated as a private file within the data archive if FORMAT is the default file FORMAT.
<b>DEVICE::/pulse/pass</b></td>
</tr>

<tr>
<td>row 2, cell 1</td>
<td><b>/path/to/my/file.ext</b> The format is identified using server registered file extensions.</td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>./path/to/my/file.ext</b> Relative file paths are resolved by the client.
<b>../path/to/my/file.ext</b></td>
</tr>
<tr>
<td>row 2, cell 1</td>
<td><b>/scratch/path/to/my/file.ext</b> Relative file paths are resolved by the client.</td>
</tr>


</table>

\b    PROTOCOL::server.host.name:port/U/R/L    server access requests - always requires the delimiter string element in string\n
\n
\b    function(arguments or name value pair list)        server side processing of data\n
\b    LIBRARY::function(arguments or name value pair list)    function plugin library \n
\b    DEVICE::function(arguments or name value pair list)    Not allowed - use DEVICE::SERVERSIDE::function()\n
\n
\b    DEVICE::FORMAT:: ...            If the DEVICE is not the default device, then a server protocol is invoked to pass
                                                the request forward (FORMAT:: ...)\n\n
Legacy exception: treat PPF and JPF formats as server protocols => no file path expansion required and ignored\n
\n
\b      PPF::/ddaname/pulse/pass/userid or PPF::ddaname/pulse/pass/userid\n
\b    JPF::pulse or JPF::/pulse\n

*
* @param data_object identifies the data object to be accessed from a source
* @param data_source identifies the location of data.
* @return a reference ID handle used to identify the accessed data in subsequent API accessor function calls.
*/
int idamGetAPI(const char* data_object, const char* data_source) {
    return idamGetAPIWithHost(data_object, data_source, nullptr, 0);
}

int idamGetAPIWithHost(const char* data_object, const char* data_source, const char* host, int port)
{
    CLIENT_FLAGS* client_flags = udaClientFlags();

    // Lock the thread
    udaLockThread();

    if (host != nullptr) {
        putIdamServerHost(host);
    }

    if (port) {
        putIdamServerPort(port);
    }

    int err = 0;
    static bool startup = true;

    //-------------------------------------------------------------------------
    // Memory Debugger

#ifdef MEMDEBUG
    mtrace();
#endif

    //-------------------------------------------------------------------------
    // Open the Logs

    UDA_LOG(UDA_LOG_DEBUG, "Calling udaStartup\n");

    static bool reopen_logs = true;

    if (udaStartup(0, client_flags, &reopen_logs) != 0) {
        udaUnlockThread();
        return PROBLEM_OPENING_LOGS;
    }

    UDA_LOG(UDA_LOG_DEBUG, "Returned from udaStartup\n");

    //-------------------------------------------------------------------------
    // Log all Arguments passed from Application

#ifdef ARGSTACK
    if(argstack == nullptr) {
        char tempFile[] = "/tmp/idamStackXXXXXX";
        mkstemp(tempFile);
        argstack = fopen(tempFile, environment.logmode);
        if(argstack != nullptr) fprintf(argstack, "idamGetAPI\n");
    }
    if(argstack != nullptr) {
        fprintf(argstack,"[%s][%s]\n", data_object, data_source);
        fflush(argstack);
    }
#endif

    //-------------------------------------------------------------------------
    // Initialise the Client Data Request Structure

    REQUEST_BLOCK request_block;
    initRequestBlock(&request_block);

    //------------------------------------------------------------------------------
    // Build the Request Data Block (Version and API dependent)

    if (startup) {
        initUdaErrorStack();
        startup = false;
    }

    if ((err = makeClientRequestBlock(&data_object, &data_source, 1, &request_block)) != 0) {
        if (udaNumErrors() == 0) {
            UDA_LOG(UDA_LOG_ERROR, "Error identifying the Data Source [%s]\n", data_source);
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, 999, "Error identifying the Data Source");
        }
        udaUnlockThread();
        return -err;
    }

    printRequestBlock(request_block);

    //-------------------------------------------------------------------------
    // Fetch Data

#ifdef TESTSERVERCLIENT
    udaUnlockThread();    
    return -1;
#endif

    int handle;
    err = idamClient(&request_block, &handle);
    if (err < 0) {
        handle = err;
    }

    //-------------------------------------------------------------------------
    // Memory Debugger Exit

#ifdef MEMDEBUG
    muntrace();
#endif

    freeRequestBlock(&request_block);
    // Unlock the thread
    udaUnlockThread();
    return handle;
}

int idamGetBatchAPI(const char** signals, const char** sources, int count, int* handles)
{
    return idamGetBatchAPIWithHost(signals, sources, count, handles, nullptr, 0);
}

int idamGetBatchAPIWithHost(const char** signals, const char** sources, int count, int* handles, const char* host, int port)
{
#ifndef FATCLIENT
    if (count < 0 || (count > 0 && handles == nullptr)) {
        return -UDA_INVALID_BATCH_ARGUMENT;
    }
    for (int i = 0; i < count; ++i) {
        handles[i] = -1;
    }
    try {
        std::vector<UDA_BATCH_ITEM> items(count);
        int rc = idamGetBatchAPIExWithHost(signals, sources, count, UDA_BATCH_RAISE, items.data(), nullptr, host, port);
        if (rc == 0) {
            for (int i = 0; i < count; ++i) {
                handles[i] = items[i].handle;
            }
        }
        return rc;
    } catch (const std::bad_alloc&) {
        return -ERROR_ALLOCATING_HEAP;
    }
#else
    CLIENT_FLAGS* client_flags = udaClientFlags();

    // Lock the thread
    udaLockThread();

    if (host != nullptr) {
        putIdamServerHost(host);
    }

    if (port) {
        putIdamServerPort(port);
    }

    static bool startup = true;

    //-------------------------------------------------------------------------
    // Memory Debugger

#ifdef MEMDEBUG
    mtrace();
#endif

    //-------------------------------------------------------------------------
    // Open the Logs

    UDA_LOG(UDA_LOG_DEBUG, "Calling udaStartup\n");

    static bool reopen_logs = true;

    if (udaStartup(0, client_flags, &reopen_logs) != 0) {
        udaUnlockThread();
        return PROBLEM_OPENING_LOGS;
    }

    UDA_LOG(UDA_LOG_DEBUG, "Returned from udaStartup\n");

    //-------------------------------------------------------------------------
    // Log all Arguments passed from Application

#ifdef ARGSTACK
    if(argstack == nullptr) {
        char tempFile[] = "/tmp/idamStackXXXXXX";
        mkstemp(tempFile);
        argstack = fopen(tempFile, environment.logmode);
        if(argstack != nullptr) fprintf(argstack, "idamGetAPI\n");
    }
    if(argstack != nullptr) {
        fprintf(argstack,"[%s][%s]\n", data_object, data_source);
        fflush(argstack);
    }
#endif

    //-------------------------------------------------------------------------
    // Initialise the Client Data Request Structure

    REQUEST_BLOCK request_block;
    initRequestBlock(&request_block);

    //------------------------------------------------------------------------------
    // Build the Request Data Block (Version and API dependent)

    if (startup) {
        initUdaErrorStack();
        startup = false;
    }

    int err = 0;
    if ((err = makeClientRequestBlock(signals, sources, count, &request_block)) != 0) {
        if (udaNumErrors() == 0) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, 999, "Error identifying the Data Source");
        }
        udaUnlockThread();
        return -err;
    }

    UDA_LOG(UDA_LOG_DEBUG, "Routine: idamGetBatchAPI\n");
    printRequestBlock(request_block);

    //-------------------------------------------------------------------------
    // Fetch Data

#ifdef TESTSERVERCLIENT
    udaUnlockThread();
    return -1;
#endif

    err = idamClient(&request_block, handles);

    //-------------------------------------------------------------------------
    // Memory Debugger Exit

#ifdef MEMDEBUG
    muntrace();
#endif

    freeRequestBlock(&request_block);
    // Unlock the thread
    udaUnlockThread();
    return err;
#endif
}

static UDA_BATCH_ERROR batchError(int index, int code, const char* message)
{
    UDA_BATCH_ERROR error{};
    error.index = index;
    error.code = code;
    copyString(message && *message ? message : "Unable to complete batch request",
               error.message, sizeof(error.message));
    return error;
}

static int publishBatchError(const UDA_BATCH_ERROR& error, UDA_BATCH_ERROR* failure)
{
    if (failure != nullptr) {
        *failure = error;
    }
    auto* stack = getUdaServerErrorStack();
    if (stack->nerrors == 0 || stack->idamerror[0].code != error.code ||
        strcmp(stack->idamerror[0].msg, error.message) != 0) {
        stack->nerrors = 0;
        initUdaErrorStack();
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, error.code, error.message);
        concatUdaError(stack);
        closeUdaError();
    }
    return error.code > 0 ? -error.code : error.code;
}

static UDA_BATCH_ERROR batchExchangeError(int index, int rc)
{
    const auto* stack = getUdaServerErrorStack();
    if (stack->nerrors != 0 && stack->idamerror[0].code != 0) {
        return batchError(index, stack->idamerror[0].code, stack->idamerror[0].msg);
    }
    return batchError(index, rc, nullptr);
}

static void initBatchResults(UDA_BATCH_ITEM* items, int count, UDA_BATCH_ERROR* failure)
{
    if (failure != nullptr) {
        *failure = {};
        failure->index = -1;
    }
    if (items != nullptr) {
        for (int i = 0; i < count; ++i) {
            items[i] = {};
            items[i].handle = -1;
            items[i].error.index = i;
        }
    }
}

struct BatchHandles {
    explicit BatchHandles(size_t count) : values(count, -1) {}
    ~BatchHandles()
    {
        for (int handle : values) {
            if (handle >= 0) {
                udaFree(handle);
            }
        }
    }
    std::vector<int> values;
};

#ifndef FATCLIENT
static void releaseBatchHandles(UDA_BATCH_ITEM* items, int count)
{
    for (int i = 0; i < count; ++i) {
        if (items[i].handle >= 0) {
            udaFree(items[i].handle);
            items[i].handle = -1;
        }
    }
}

static int takeBatchResult(int index, int& handle, bool collect, UDA_BATCH_ITEM& item, UDA_BATCH_ERROR* failure)
{
    if (handle < 0) {
        return publishBatchError(batchError(-1, ERROR_CONDITION_UNKNOWN, "Batch result did not contain a handle"), failure);
    }
    const int code = getIdamErrorCode(handle);
    if (code != 0) {
        auto error = batchError(index, code, getIdamErrorMsg(handle));
        udaFree(handle);
        handle = -1;
        if (!collect) {
            return publishBatchError(error, failure);
        }
        item.error = error;
    } else {
        item.handle = handle;
        handle = -1;
    }
    return 0;
}

static int getBatch(const char** signals, const char** sources, int count, UDA_BATCH_ERROR_POLICY policy,
                    UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure)
{
    auto* client_flags = udaClientFlags();
    static bool reopen_logs = true;
    if (udaStartup(0, client_flags, &reopen_logs) != 0) {
        return publishBatchError(batchError(-1, PROBLEM_OPENING_LOGS, "Unable to open client logs"), failure);
    }

    REQUEST_BLOCK request_block{};
    std::unique_ptr<REQUEST_BLOCK, decltype(&freeRequestBlock)> owner(&request_block, freeRequestBlock);
    request_block.requests = static_cast<REQUEST_DATA*>(calloc(count, sizeof(REQUEST_DATA)));
    if (request_block.requests == nullptr) {
        return publishBatchError(batchError(-1, ERROR_ALLOCATING_HEAP, "Unable to allocate batch requests"), failure);
    }

    const bool collect = policy == UDA_BATCH_COLLECT;
    std::vector<int> input_indices;
    input_indices.reserve(count);
    for (int i = 0; i < count; ++i) {
        auto* request = &request_block.requests[request_block.num_requests];
        initRequestData(request);
        initUdaErrorStack();
        int err;
        if (signals[i] == nullptr || sources[i] == nullptr) {
            err = UDA_INVALID_BATCH_ARGUMENT;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Signal and source must be strings");
        } else {
            err = makeClientRequestData(signals[i], sources[i], request);
        }
        if (err != 0) {
            auto* stack = getUdaServerErrorStack();
            stack->nerrors = 0;
            concatUdaError(stack);
            closeUdaError();
            auto error = batchExchangeError(i, err);
            if (!collect) {
                return publishBatchError(error, failure);
            }
            items[i].error = error;
            stack->nerrors = 0;
            continue;
        }
        ++request_block.num_requests;
        input_indices.push_back(i);
    }

    if (input_indices.empty()) {
        return 0;
    }
    BatchHandles handles(input_indices.size());
    int failed_index = -1;
    int rc = idamClientBatch(&request_block, handles.values.data(), collect, &failed_index);
    if (rc == -UDA_BATCH_UNSUPPORTED && failed_index < 0 && !client_flags->get_meta) {
        // The server has completed the handshake. No batch has been sent.
        for (size_t i = 0; i < input_indices.size(); ++i) {
            REQUEST_BLOCK single{1, &request_block.requests[i]};
            const int index = input_indices[i];
            rc = idamClientBatch(&single, &handles.values[i], collect, &failed_index);
            if (rc != 0) {
                auto error = batchExchangeError(failed_index == 0 ? index : -1, rc);
                if (!collect || error.index < 0) {
                    releaseBatchHandles(items, count);
                    return publishBatchError(error, failure);
                }
                items[index].error = error;
            } else if ((rc = takeBatchResult(index, handles.values[i], collect, items[index], failure)) != 0) {
                releaseBatchHandles(items, count);
                return rc;
            }
        }
        getUdaServerErrorStack()->nerrors = 0;
        return 0;
    }

    if (rc != 0) {
        const int index = failed_index >= 0 ? input_indices[failed_index] : -1;
        return publishBatchError(batchExchangeError(index, rc), failure);
    }
    for (size_t i = 0; i < handles.values.size(); ++i) {
        const int index = input_indices[i];
        rc = takeBatchResult(index, handles.values[i], collect, items[index], failure);
        if (rc != 0) {
            releaseBatchHandles(items, count);
            return rc;
        }
    }
    return 0;
}

int idamGetBatchAPIExWithHost(const char** signals, const char** sources, int count,
                            UDA_BATCH_ERROR_POLICY policy, UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure,
                            const char* host, int port)
{
    struct ThreadLock {
        ThreadLock() { udaLockThread(); }
        ~ThreadLock() { udaUnlockThread(); }
    } lock;

    getUdaServerErrorStack()->nerrors = 0;
    initBatchResults(items, count, failure);
    if (count < 0 || (count > 0 && (signals == nullptr || sources == nullptr || items == nullptr)) ||
        (policy != UDA_BATCH_RAISE && policy != UDA_BATCH_COLLECT)) {
        return publishBatchError(batchError(-1, UDA_INVALID_BATCH_ARGUMENT, "Invalid batch arguments"), failure);
    }
    if (count == 0) {
        return 0;
    }
    if (host != nullptr) {
        putIdamServerHost(host);
    }
    if (port != 0) {
        putIdamServerPort(port);
    }
    try {
        return getBatch(signals, sources, count, policy, items, failure);
    } catch (const std::bad_alloc&) {
        releaseBatchHandles(items, count);
        return publishBatchError(batchError(-1, ERROR_ALLOCATING_HEAP, "Unable to allocate batch results"), failure);
    }
}

#else
int idamGetBatchAPIExWithHost(const char** signals, const char** sources, int count,
                            UDA_BATCH_ERROR_POLICY policy, UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure,
                            const char* host, int port)
{
    initBatchResults(items, count, failure);
    if (policy != UDA_BATCH_RAISE) {
        return publishBatchError(batchError(-1, UDA_BATCH_UNSUPPORTED,
                                             "Batch collection requires the network client"), failure);
    }
    if (count < 0 || (count > 0 && (signals == nullptr || sources == nullptr || items == nullptr))) {
        return publishBatchError(batchError(-1, UDA_INVALID_BATCH_ARGUMENT, "Invalid batch arguments"), failure);
    }
    if (count == 0) {
        return 0;
    }
    for (int i = 0; i < count; ++i) {
        if (signals[i] == nullptr || sources[i] == nullptr) {
            return publishBatchError(batchError(i, UDA_INVALID_BATCH_ARGUMENT, "Signal and source must be strings"), failure);
        }
    }
    try {
        BatchHandles handles(count);
        int rc = idamGetBatchAPIWithHost(signals, sources, count, handles.values.data(), host, port);
        if (rc != 0) {
            return publishBatchError(batchExchangeError(-1, rc), failure);
        }
        for (int i = 0; i < count; ++i) {
            const int code = getIdamErrorCode(handles.values[i]);
            if (code != 0) {
                auto error = batchError(i, code, getIdamErrorMsg(handles.values[i]));
                return publishBatchError(error, failure);
            }
        }
        for (int i = 0; i < count; ++i) {
            items[i].handle = handles.values[i];
            handles.values[i] = -1;
        }
        return 0;
    } catch (const std::bad_alloc&) {
        return publishBatchError(batchError(-1, ERROR_ALLOCATING_HEAP, "Unable to allocate batch results"), failure);
    }
}
#endif

int idamGetBatchAPIEx(const char** signals, const char** sources, int count,
                     UDA_BATCH_ERROR_POLICY policy, UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure)
{
    return idamGetBatchAPIExWithHost(signals, sources, count, policy, items, failure, nullptr, 0);
}
