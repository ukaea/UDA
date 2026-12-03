// libuda_plugins_legacy: the deprecated plugin API, kept so that existing plugin source still builds and its errors
// and log messages still reach the server. To be removed in 3.0.
//
// Before interface version 2, plugins reported through the library-global error stack and logger (addIdamError(),
// UDA_LOG, RAISE_PLUGIN_ERROR, ...) and the helper forms that use them (makeRequestData(), printDataBlock(), ...).
// libuda_plugins no longer contains that state, so this library provides those names for plugins that still use them:
//
//   - errors go to an error stack held here, which the server collects after each plugin call;
//   - log messages go to the server's log, through the sink the server installs before each call;
//   - the helper forms call the new uda...() forms in libuda_plugins with a diagnostics context for the above.
//
// The server reaches this state through udaLegacyPluginBegin() / udaLegacyPluginEnd() (see legacyPluginHooks.h). It
// is plain process-wide state: the server makes one plugin call at a time.
//
// Every definition below has the same name as one in the client and server libraries. That is deliberate and safe:
// the server does not link this library, and a plugin is bound either to this copy (macOS, Windows) or, on Linux, to
// the server's if the server exports it first; both reach the server's error stack and log. This file therefore never
// calls those names itself, only the static functions below, so it behaves the same whichever copy a caller reaches.

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

#include <clientserver/errorLog.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/printStructs.h>
#include <clientserver/parseXML.h>
#include <clientserver/actionStructs.h>
#include <clientserver/udaDiagnostics.h>
#include <logging/logging.h>
#include <server/serverSubsetData.h>

#include "legacyPluginHooks.h"

namespace {

std::vector<UDA_ERROR> legacy_errors;

UDA_LOG_SINK_FUNCTION host_log_function = nullptr;   // installed by the server for the duration of a plugin call
void* host_log_context = nullptr;
int host_log_level = UDA_LOG_NONE;

int add_error(int type, const char* location, int code, const char* msg)
{
    legacy_errors.push_back(udaMakeError(type, location, code, msg));
    return 0;
}

int error_sink(void*, int type, const char* location, int code, const char* msg)
{
    return add_error(type, location, code, msg);
}

void log_sink(void*, int level, const char* file, int line, const char* message)
{
    if (host_log_function != nullptr && level >= host_log_level) {
        host_log_function(host_log_context, level, file, line, message);
    }
}

// The diagnostics context for the helper forms below: errors to this library's stack, logging to the server
UDA_DIAGNOSTICS diagnostics()
{
    UDA_DIAGNOSTICS diag = {};
    diag.error_function = error_sink;
    diag.log_function = log_sink;
    diag.log_level = host_log_function != nullptr ? host_log_level : UDA_LOG_NONE;
    return diag;
}

void log_v(int level, const char* file, int line, const char* fmt, va_list args)
{
    UDA_DIAGNOSTICS diag = diagnostics();
    udaDiagLogV(&diag, level, file, line, fmt, args);
}

} // namespace

//--------------------------------------------------------------------------------------------------------------------
// Server hooks

extern "C" LIBRARY_API void udaLegacyPluginBegin(UDA_LOG_SINK_FUNCTION log_function, void* log_context, int log_level)
{
    host_log_function = log_function;
    host_log_context = log_context;
    host_log_level = log_level;
}

extern "C" LIBRARY_API void udaLegacyPluginEnd(UDA_ERROR_STACK* error_stack)
{
    for (const auto& error : legacy_errors) {
        if (error_stack != nullptr && error_stack->nerrors < UDA_MAX_ERRORS) {
            error_stack->idamerror[error_stack->nerrors++] = error;
        }
    }
    legacy_errors.clear();
    host_log_function = nullptr;
    host_log_context = nullptr;
    host_log_level = UDA_LOG_NONE;
}

//--------------------------------------------------------------------------------------------------------------------
// Error stack (clientserver/errorLog.h)

int udaNumErrors()
{
    return static_cast<int>(legacy_errors.size());
}

void initUdaErrorStack()
{
    legacy_errors.clear();
}

void closeUdaError()
{
    legacy_errors.clear();
}

void printIdamErrorStack()
{
    int i = 1;
    for (const auto& error : legacy_errors) {
        UDA_DIAGNOSTICS diag = diagnostics();
        udaDiagLog(&diag, UDA_LOG_DEBUG, __FILE__, __LINE__, "%d %d %d %s %s", i++, error.type, error.code,
                   error.location, error.msg);
    }
}

void addIdamError(int type, const char* location, int code, const char* msg)
{
    add_error(type, location, code, msg);
}

// Moves rather than copies (the client and server versions copy and leave clearing to closeUdaError()), so that
// records a plugin has already put on its interface are not collected a second time by udaLegacyPluginEnd()
void concatUdaError(UDA_ERROR_STACK* errorstackout)
{
    if (errorstackout != nullptr) {
        for (const auto& error : legacy_errors) {
            if (errorstackout->nerrors < UDA_MAX_ERRORS) {
                errorstackout->idamerror[errorstackout->nerrors++] = error;
            }
        }
    }
    legacy_errors.clear();
}

void freeIdamErrorStack(UDA_ERROR_STACK* errorstack)
{
    if (errorstack != nullptr) {
        errorstack->nerrors = 0;
    }
}

//--------------------------------------------------------------------------------------------------------------------
// Logging (logging/logging.h): the server owns the log files and level, so only the writing functions do anything

LOG_LEVEL udaGetLogLevel()
{
    return host_log_function != nullptr ? (LOG_LEVEL)host_log_level : UDA_LOG_NONE;
}

void udaSetLogLevel(LOG_LEVEL) {}
void udaCloseLogging() {}
void udaSetLogFile(LOG_LEVEL, FILE*) {}
void udaLogWithFunc(LOG_LEVEL, logFunc) {}

void udaLog(LOG_LEVEL mode, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    log_v(mode, "", 0, fmt, args);
    va_end(args);
}

void udaLogLine(LOG_LEVEL mode, const char* file, int line, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    log_v(mode, file, line, fmt, args);
    va_end(args);
}

//--------------------------------------------------------------------------------------------------------------------
// Helper forms that report through the library-global error stack and logger

int make_request_block(REQUEST_BLOCK* request_block, PLUGINLIST pluginList, const ENVIRONMENT* environment)
{
    UDA_DIAGNOSTICS diag = diagnostics();
    return udaMakeRequestBlock(&diag, request_block, pluginList, environment);
}

int makeRequestData(REQUEST_DATA* request, PLUGINLIST pluginList, const ENVIRONMENT* environment)
{
    UDA_DIAGNOSTICS diag = diagnostics();
    return udaMakeRequestData(&diag, request, pluginList, environment);
}

int name_value_pairs(const char* pairList, NAMEVALUELIST* nameValueList, unsigned short strip)
{
    UDA_DIAGNOSTICS diag = diagnostics();
    return udaNameValuePairs(&diag, pairList, nameValueList, strip);
}

void expand_environment_variables(char* path)
{
    UDA_DIAGNOSTICS diag = diagnostics();
    udaExpandEnvironmentVariables(&diag, path);
}

int serverSubsetData(DATA_BLOCK* data_block, const ACTION& action, LOGMALLOCLIST* logmalloclist)
{
    UDA_DIAGNOSTICS diag = diagnostics();
    return udaServerSubsetData(&diag, data_block, action, logmalloclist);
}

#define UDA_LEGACY_PRINT(NAME, NEW_NAME, TYPE) \
    void NAME(TYPE str) \
    { \
        UDA_DIAGNOSTICS diag = diagnostics(); \
        NEW_NAME(&diag, str); \
    }

UDA_LEGACY_PRINT(printRequestData, udaPrintRequestData, REQUEST_DATA)
UDA_LEGACY_PRINT(printRequestBlock, udaPrintRequestBlock, REQUEST_BLOCK)
UDA_LEGACY_PRINT(printClientBlock, udaPrintClientBlock, CLIENT_BLOCK)
UDA_LEGACY_PRINT(printServerBlock, udaPrintServerBlock, SERVER_BLOCK)
UDA_LEGACY_PRINT(printDataBlockList, udaPrintDataBlockList, DATA_BLOCK_LIST)
UDA_LEGACY_PRINT(printDataBlock, udaPrintDataBlock, DATA_BLOCK)
UDA_LEGACY_PRINT(printSystemConfig, udaPrintSystemConfig, SYSTEM_CONFIG)
UDA_LEGACY_PRINT(printDataSystem, udaPrintDataSystem, DATA_SYSTEM)
UDA_LEGACY_PRINT(printDataSource, udaPrintDataSource, DATA_SOURCE)
UDA_LEGACY_PRINT(printSignal, udaPrintSignal, SIGNAL)
UDA_LEGACY_PRINT(printSignalDesc, udaPrintSignalDesc, SIGNAL_DESC)
UDA_LEGACY_PRINT(printAction, udaPrintAction, ACTION)
UDA_LEGACY_PRINT(printActions, udaPrintActions, ACTIONS)
