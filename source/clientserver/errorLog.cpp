#include "errorLog.h"
#include "errorLogInternal.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <logging/logging.h>
#include <clientserver/logText.h>
#include <clientserver/stringUtils.h>

static std::vector<UDA_ERROR> udaerrorstack;

int udaNumErrors()
{
    return static_cast<int>(udaerrorstack.size());
}

void udaErrorLog(CLIENT_BLOCK client_block, REQUEST_BLOCK request_block, UDA_ERROR_STACK* error_stack)
{
    UDA_ERROR* errors = nullptr;
    unsigned int nerrors;

    if (error_stack == nullptr) {
        errors = udaerrorstack.data();
        nerrors = udaerrorstack.size();
    } else {
        errors = error_stack->idamerror;
        nerrors = error_stack->nerrors;
    }

    if (nerrors == 0) {
        return;
    }

    time_t calendar;
    time(&calendar);

    struct tm* broken = gmtime(&calendar);

    static char accessdate[UDA_DATE_LENGTH];     // The Calendar Time as a formatted String
    
#ifndef _WIN32
    asctime_r(broken, accessdate);
#else
    asctime_s(accessdate, UDA_DATE_LENGTH, broken);
#endif

    convertNonPrintable2(accessdate);
    TrimString(accessdate);

    // The client chooses most of this text, and error messages can quote it
    using uda::logText;
    const std::string uid = logText(client_block.uid);

    for (int i = 0; i < request_block.num_requests; ++i) {
        auto request = &request_block.requests[i];
        udaLog(UDA_LOG_ERROR, "0 %s [%s] [%d %s %d %d %s %s %s %s %s %s %s]\n",
               uid.c_str(), accessdate, request->request, logText(request->signal).c_str(), request->exp_number,
               request->pass, logText(request->tpass).c_str(), logText(request->path).c_str(),
               logText(request->file).c_str(), logText(request->format).c_str(), logText(request->archive).c_str(),
               logText(request->device_name).c_str(), logText(request->server).c_str());
    }

    for (unsigned int i = 0; i < nerrors; i++) {
        udaLog(UDA_LOG_ERROR, "1 %s [%s] %d %d [%s] [%s]\n", uid.c_str(), accessdate,
                errors[i].type, errors[i].code, logText(errors[i].location).c_str(), logText(errors[i].msg).c_str());
    }
}

// Initialise the Error Stack

void initUdaErrorStack()
{
    udaerrorstack.clear();
}

void printIdamErrorStack()
{
    if (udaerrorstack.empty()) {
        UDA_LOG(UDA_LOG_DEBUG, "Empty Error Stack\n");
        return;
    }
    int i = 1;
    for (const auto& error : udaerrorstack) {
        UDA_LOG(UDA_LOG_DEBUG, "%d %d %d %s %s\n", i, error.type, error.code, error.location, error.msg);
        ++i;
    }
}

// Add an Error to the Stack
//
// Error Classes:     0 => System Error (i.e. a Non Zero errno)
//            1 => Code Error
//            2 => Plugin Error


void addIdamError(int type, const char* location, int code, const char* msg)
{
    udaerrorstack.push_back(udaMakeError(type, location, code, msg));
}

// Remove the errors recorded since the stack held mark errors, and return how many were removed. The first removed message
// is copied to first_msg (when it is not null; len is its size).
int udaDiscardErrorsSince(int mark, char* first_msg, size_t len)
{
    if (mark < 0) {
        mark = 0;
    }
    const size_t keep = static_cast<size_t>(mark);
    if (udaerrorstack.size() <= keep) {
        if (first_msg != nullptr && len > 0) {
            first_msg[0] = '\0';
        }
        return 0;
    }
    if (first_msg != nullptr && len > 0) {
        strncpy(first_msg, udaerrorstack[keep].msg, len - 1);
        first_msg[len - 1] = '\0';
    }
    const int removed = static_cast<int>(udaerrorstack.size() - keep);
    udaerrorstack.resize(keep);
    return removed;
}

// Concatenate Error Stack structures

void concatUdaError(UDA_ERROR_STACK* errorstackout)
{
    if (udaerrorstack.empty()) {
        return;
    }

    unsigned int iold = errorstackout->nerrors;
    unsigned int inew = udaerrorstack.size() + errorstackout->nerrors;
	if (inew > UDA_MAX_ERRORS) {
		inew = UDA_MAX_ERRORS;
	}

    for (unsigned int i = iold; i < inew; i++) {
        errorstackout->idamerror[i] = udaerrorstack[i - iold];
    }
    errorstackout->nerrors = inew;
}

void freeIdamErrorStack(UDA_ERROR_STACK* errorstack)
{
    // "FIX" : this is causing segfaults when using multiple clients (eg. get and put) 
    //         apparently due to both trying to free the same memory. Needs fixing properly.
      
    errorstack->nerrors = 0;
}

// Free Stack Heap

void closeUdaError()
{
    initUdaErrorStack();
}

void udaMoveErrorsFromStack(UDA_ERROR_STACK* source)
{
    if (source == nullptr) {
        return;
    }
    auto same = [](const UDA_ERROR& a, const UDA_ERROR& b) {
        return a.type == b.type && a.code == b.code && strcmp(a.location, b.location) == 0 && strcmp(a.msg, b.msg) == 0;
    };
    // Copied as they are: re-adding them with addIdamError() would append the strerror() text to system errors again
    unsigned int count = source->nerrors < UDA_MAX_ERRORS ? source->nerrors : UDA_MAX_ERRORS;
    for (unsigned int i = 0; i < count; ++i) {
        const UDA_ERROR& error = source->idamerror[i];
        if (std::none_of(udaerrorstack.begin(), udaerrorstack.end(), [&](const UDA_ERROR& e) { return same(e, error); })) {
            udaerrorstack.push_back(error);
        }
    }
    source->nerrors = 0;
}

void udaMoveErrorsToServerBlock(SERVER_BLOCK* server_block, int request_err)
{
    concatUdaError(&server_block->idamerrorstack);
    closeUdaError();

    if (udaEnsureErrorRecorded(&server_block->idamerrorstack, request_err, __func__)) {
        UDA_LOG(UDA_LOG_WARN, "Request failed with error %d but no error was recorded: adding fallback error\n",
                request_err);
    }

    if (server_block->idamerrorstack.nerrors > 0) {
        UDA_ERROR* root_cause = &server_block->idamerrorstack.idamerror[0];
        if (root_cause->code == 0) {
            // Clients take the outcome from this code, and the server decides by it whether to send the data
            root_cause->code = request_err != 0 ? request_err : 999;
        }
        server_block->error = root_cause->code;
        strcpy(server_block->msg, root_cause->msg);
    }
}

// Diagnostics context forwarding to this library's own error stack and logger

namespace {

int global_error_sink(void*, int type, const char* location, int code, const char* message)
{
    addIdamError(type, location, code, message);
    return 0;
}

void global_log_sink(void*, int level, const char* file, int line, const char* message)
{
    udaLogLine((LOG_LEVEL)level, file, line, "%s\n", message);
}

} // namespace

UDA_DIAGNOSTICS udaGlobalDiagnostics()
{
    UDA_DIAGNOSTICS diag = {};
    diag.error_function = global_error_sink;
    diag.log_function = global_log_sink;
    diag.log_level = (int)udaGetLogLevel();
    return diag;
}
