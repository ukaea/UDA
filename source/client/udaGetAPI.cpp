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

#include <mutex>
#ifndef _WIN32
#  include <pthread.h>
#endif

#ifndef _WIN32
#  include <strings.h>
#endif

#include <logging/logging.h>
#include <clientserver/initStructs.h>
#include <clientserver/errorLog.h>
#include <clientserver/printStructs.h>
#include <clientserver/stringUtils.h>
#include <clientserver/udaErrors.h>

#include "makeClientRequestBlock.h"
#include "startup.h"
#include "udaClient.h"
#include "connection.h"
#include <memory>

#include "interruptCancel.h"
#include "accAPI.h"
#include "getEnvironment.h"

#include <cstring>
#include <new>
#include <utility>
#include <vector>

#ifdef MEMDEBUG
#include <mcheck.h>
#endif

namespace {

#ifndef _WIN32
// Child of fork() shares the parent's connection: stop cancel (and a SIGINT handler inherited from a
// request in progress in the parent) from acting on it. Async-signal-safe.
void reset_cancel_after_fork()
{
    forgetConnectionAfterFork();
    uda::client::resetInterruptCancelAfterFork();
}
#endif

// Cancellation is only effective while a get is in progress (see setGetScopeActive).
struct GetActive {
    GetActive()
    {
        registerForkHandler();
        setGetScopeActive(1);
    }
    ~GetActive() { setGetScopeActive(0); }
    GetActive(const GetActive&) = delete;
    GetActive& operator=(const GetActive&) = delete;

    // Reset the cancel state in the child of fork() (pthread_atfork also covers Python's os.fork).
    // Registered on first use, not at library load, and never removed (no unregister).
    static void registerForkHandler()
    {
#ifndef _WIN32
        static std::once_flag once;
        std::call_once(once, [] { pthread_atfork(nullptr, nullptr, reset_cancel_after_fork); });
#endif
    }
};

// One get request: cancellation is possible (GetActive) and SIGINT cancels it (the interrupt scope). The members are
// declared in this order so that they are entered in it and left in the reverse: the interrupt handler is installed
// after the get is marked active and removed before it is marked inactive. Construct and destroy it while holding
// udaLockThread().
struct GetScope {
    GetActive active;
    uda::client::InterruptCancelScope interrupt_cancel;
};

} // namespace

int udaCancelAPI(void)
{
    // Deliberately not under udaLockThread(): the request thread holds that lock.
    return cancelConnection();
}

int udaSetInterruptCancel(int enable)
{
    return uda::client::setInterruptCancel(enable != 0);
}

int udaGetInterruptCancel(void)
{
    return uda::client::interruptCancelEnabled() ? 1 : 0;
}

int udaSetThreadInterruptCancel(int setting)
{
    return uda::client::setThreadInterruptCancel(setting);
}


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

    initUdaErrorStack(); // what this call records must not follow an earlier call's records
    if ((err = makeClientRequestBlock(&data_object, &data_source, 1, &request_block)) != 0) {
        if (udaNumErrors() == 0) {
            UDA_LOG(UDA_LOG_ERROR, "Error identifying the Data Source [%s]\n", data_source);
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, 999, "Error identifying the Data Source");
        }
        freeRequestBlock(&request_block);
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
    {
        GetScope get_scope;
        err = idamClient(&request_block, &handle);
    }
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

// Batch failures that happen before anything is sent, and the error helpers shared with the policy API below

static UDA_BATCH_ERROR batchError(int index, int code, const char* message)
{
    UDA_BATCH_ERROR error{};
    error.index = index;
    error.code = code;
    copyString(message && *message ? message : "Unable to complete batch request", error.message,
               sizeof(error.message));
    return error;
}

// Report a failure of the whole call: describe it in `failure` and in the client's error stack, where the accessors of
// the single-request API (getIdamErrorCode and getIdamErrorMsg on the returned code) look for it.
static int publishBatchError(const UDA_BATCH_ERROR& error, UDA_BATCH_ERROR* failure)
{
    if (failure != nullptr) {
        *failure = error;
    }
    // The error is usually on the stack already (put there by the call that failed): only write it when it is not,
    // so that the original record, with its location, is kept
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

int idamGetBatchAPI(const char** signals, const char** sources, int count, int* handles)
{
    return idamGetBatchAPIWithHost(signals, sources, count, handles, nullptr, 0);
}

int idamGetBatchAPIWithHost(const char** signals, const char** sources, int count, int* handles, const char* host, int port)
{
    // Lock the thread: the error stack is shared, so nothing, an argument error included, may touch it before this
    udaLockThread();

    if (count < 0 || (count > 0 && (signals == nullptr || sources == nullptr || handles == nullptr))) {
        // Rather than crash on them. The client's error accessors read the stack of the last server reply for a
        // failed call, so the error goes there, as for the policy API.
        const int rc = publishBatchError(batchError(-1, UDA_INVALID_BATCH_ARGUMENT, "Invalid batch arguments"), nullptr);
        udaUnlockThread();
        return rc;
    }

    CLIENT_FLAGS* client_flags = udaClientFlags();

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
        const int rc = publishBatchError(batchError(-1, PROBLEM_OPENING_LOGS, "Unable to open client logs"), nullptr);
        udaUnlockThread();
        return rc;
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
    initUdaErrorStack(); // what this call records must not follow an earlier call's records
    if ((err = makeClientRequestBlock(signals, sources, count, &request_block)) != 0) {
        if (udaNumErrors() == 0) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, 999, "Error identifying the Data Source");
        }
        // Make this call's error the one the error accessors report, not that of an earlier server reply
        auto* stack = getUdaServerErrorStack();
        stack->nerrors = 0;
        concatUdaError(stack);
        closeUdaError();
        freeRequestBlock(&request_block);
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

    {
        GetScope get_scope;
        err = idamClient(&request_block, handles);
    }

    //-------------------------------------------------------------------------
    // Memory Debugger Exit

#ifdef MEMDEBUG
    muntrace();
#endif

    freeRequestBlock(&request_block);
    // Unlock the thread
    udaUnlockThread();
    return err;
}

//----------------------------------------------------------------------------------------------------------------------
// Batch requests with an error policy

#ifndef FATCLIENT
// The error the client recorded for a failed exchange (its first stack entry), else the return code itself
static UDA_BATCH_ERROR exchangeError(int index, int rc)
{
    const auto* stack = getUdaServerErrorStack();
    if (stack->nerrors != 0 && stack->idamerror[0].code != 0) {
        return batchError(index, stack->idamerror[0].code, stack->idamerror[0].msg);
    }
    return batchError(index, rc, nullptr);
}

// The error a local check of a request (makeClientRequestData) recorded: those go to this client's own error stack, not
// to the one of the last server reply that exchangeError reads, which would still hold an earlier call's error.
static UDA_BATCH_ERROR localError(int index, int rc)
{
    auto stack = std::make_unique<UDA_ERROR_STACK>(); // tens of kB: not on the call stack
    stack->nerrors = 0;
    concatUdaError(stack.get());
    if (stack->nerrors != 0 && stack->idamerror[0].code != 0) {
        return batchError(index, stack->idamerror[0].code, stack->idamerror[0].msg);
    }
    return batchError(index, rc, nullptr);
}
#endif

static void initBatchResults(UDA_BATCH_ITEM* items, int count, UDA_BATCH_ERROR* failure)
{
    if (failure != nullptr) {
        *failure = {};
        failure->index = -1;
    }
    for (int i = 0; items != nullptr && i < count; ++i) {
        items[i] = {};
        items[i].handle = -1;
        items[i].error.index = i;
    }
}

// Releases the handles it still holds
#ifndef FATCLIENT
struct BatchHandles {
    explicit BatchHandles(size_t count) : values(count, -1) {}
    BatchHandles(const BatchHandles&) = delete;
    BatchHandles& operator=(const BatchHandles&) = delete;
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

static int getBatch(const char** signals, const char** sources, int count, UDA_BATCH_ERROR_POLICY policy,
                    UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure)
{
    auto* client_flags = udaClientFlags();
    static bool reopen_logs = true;
    if (udaStartup(0, client_flags, &reopen_logs) != 0) {
        return publishBatchError(batchError(-1, PROBLEM_OPENING_LOGS, "Unable to open client logs"), failure);
    }

    const bool collect = policy == UDA_BATCH_COLLECT;

    // Requests that cannot be built are failures of those requests: with collect the rest still go to the server
    REQUEST_BLOCK request_block{};
    request_block.requests = static_cast<REQUEST_DATA*>(calloc(count, sizeof(REQUEST_DATA)));
    if (request_block.requests == nullptr) {
        return publishBatchError(batchError(-1, ERROR_ALLOCATING_HEAP, "Unable to allocate batch requests"), failure);
    }
    struct Owner {
        REQUEST_BLOCK* block;
        ~Owner() { freeRequestBlock(block); }
    } owner{&request_block};

    std::vector<int> input_indices; // Input index of each request sent
    input_indices.reserve(count);
    for (int i = 0; i < count; ++i) {
        REQUEST_DATA* request = &request_block.requests[request_block.num_requests];
        initRequestData(request);
        initUdaErrorStack();
        int err;
        if (signals[i] == nullptr || sources[i] == nullptr) {
            err = UDA_INVALID_BATCH_ARGUMENT;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Signal and source must be strings");
        } else {
            err = makeClientRequestData(signals[i], sources[i], request);
        }
        if (err == 0) {
            ++request_block.num_requests;
            input_indices.push_back(i);
            continue;
        }
        const UDA_BATCH_ERROR error = localError(i, err);
        if (!collect) {
            return publishBatchError(error, failure);
        }
        items[i].error = error;
        initUdaErrorStack();
    }

    printRequestBlock(request_block);

    BatchHandles handles(input_indices.size());
    if (!input_indices.empty()) {
        int failed_index = -1;
        int rc;
        {
            GetScope get_scope;
            rc = idamClientBatch(&request_block, handles.values.data(), collect, &failed_index);
        }
        if (rc != 0) {
            const int index = failed_index >= 0 ? input_indices[failed_index] : -1;
            return publishBatchError(exchangeError(index, rc), failure);
        }
    }

    // Each handle holds the outcome of its request: a failed one has an error code and message
    for (size_t i = 0; i < input_indices.size(); ++i) {
        const int index = input_indices[i];
        int& handle = handles.values[i];
        const int code = getIdamErrorCode(handle);
        if (code == 0) {
            continue;
        }
        const UDA_BATCH_ERROR error = batchError(index, code, getIdamErrorMsg(handle));
        if (!collect) {
            return publishBatchError(error, failure);
        }
        items[index].error = error;
        udaFree(std::exchange(handle, -1));
    }
    for (size_t i = 0; i < input_indices.size(); ++i) {
        items[input_indices[i]].handle = std::exchange(handles.values[i], -1);
    }
    return 0;
}
#endif

int idamGetBatchAPIExWithHost(const char** signals, const char** sources, int count, UDA_BATCH_ERROR_POLICY policy,
                              UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure, const char* host, int port)
{
    // The error stack is shared: take the lock before anything, an argument error included, touches it
    struct ThreadLock {
        ThreadLock() { udaLockThread(); }
        ~ThreadLock() { udaUnlockThread(); }
    } lock;

    initBatchResults(items, count, failure);
    if (count < 0 || (count > 0 && (signals == nullptr || sources == nullptr || items == nullptr)) ||
        (policy != UDA_BATCH_RAISE && policy != UDA_BATCH_COLLECT)) {
        return publishBatchError(batchError(-1, UDA_INVALID_BATCH_ARGUMENT, "Invalid batch arguments"), failure);
    }
    if (count == 0) {
        return 0;
    }

#ifdef FATCLIENT
    // The fat client has no server to ask for per-request results or the extended reply: use idamGetBatchAPI
    return publishBatchError(batchError(-1, UDA_BATCH_UNSUPPORTED, "Batch error policies require the network client"),
                             failure);
#else
    if (host != nullptr) {
        putIdamServerHost(host);
    }
    if (port != 0) {
        putIdamServerPort(port);
    }
    try {
        return getBatch(signals, sources, count, policy, items, failure);
    } catch (const std::bad_alloc&) {
        return publishBatchError(batchError(-1, ERROR_ALLOCATING_HEAP, "Unable to allocate batch results"), failure);
    }
#endif
}

int idamGetBatchAPIEx(const char** signals, const char** sources, int count, UDA_BATCH_ERROR_POLICY policy,
                      UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure)
{
    return idamGetBatchAPIExWithHost(signals, sources, count, policy, items, failure, nullptr, 0);
}
