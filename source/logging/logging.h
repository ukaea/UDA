#ifndef UDA_LOGGING_IDAMLOG_H
#define UDA_LOGGING_IDAMLOG_H

#include <stdio.h>
#include <string.h>
#include <clientserver/export.h>

#ifndef _WIN32
// Not needed here: kept because existing code relies on these arriving through this header
#  include <libgen.h>
#  include <time.h>
#  include <sys/time.h>
#  include <stdint.h>
#endif

// UDA_LOG writes to the logger of the library it is compiled into. Code without one (the plugin support library, and
// plugins that opt out of the deprecated plugin API: see UDA_NO_GLOBAL_DIAGNOSTICS in clientserver/export.h) does not
// get it, so any use fails to compile. Shared code logs through a UDA_DIAGNOSTICS context (UDA_DIAG_LOG in
// clientserver/udaDiagnostics.h) and plugins through their interface (UDA_PLUGIN_LOG in plugins/udaPlugin.h).
#ifndef UDA_NO_GLOBAL_DIAGNOSTICS
// The level is checked before the message is formatted
#  define UDA_LOG(LEVEL, FMT, ...) \
    do { \
        if ((LEVEL) >= udaGetLogLevel()) { \
            udaLogLine(LEVEL, __FILE__, __LINE__, FMT, ##__VA_ARGS__); \
        } \
    } while (0)
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum LogLevel {
    UDA_LOG_DEBUG = 1,
    UDA_LOG_INFO = 2,
    UDA_LOG_WARN = 3,
    UDA_LOG_ERROR = 4,
    UDA_LOG_ACCESS = 5,
    UDA_LOG_NONE = 6
} LOG_LEVEL;

typedef void (* logFunc)(FILE*);

#ifndef UDA_NO_GLOBAL_DIAGNOSTICS

#define UDA_LOG_DEPRECATED UDA_PLUGIN_DEPRECATED("plugins should log with UDA_PLUGIN_LOG (plugins/udaPlugin.h)")

UDA_LOG_DEPRECATED LIBRARY_API void udaSetLogLevel(LOG_LEVEL level);
UDA_LOG_DEPRECATED LIBRARY_API LOG_LEVEL udaGetLogLevel();
UDA_LOG_DEPRECATED LIBRARY_API void udaCloseLogging();
UDA_LOG_DEPRECATED LIBRARY_API void udaSetLogFile(LOG_LEVEL mode, FILE* file);
UDA_LOG_DEPRECATED LIBRARY_API void udaLogWithFunc(LOG_LEVEL mode, logFunc func);
UDA_LOG_DEPRECATED LIBRARY_API void udaLog(LOG_LEVEL mode, const char* fmt, ...);

/**
 * Write a log message in the standard layout, "<UTC time>Z, <file>:<line> >> <message>", with file reduced to its
 * base name. UDA_LOG and the client and server diagnostics and plugin log sinks all write through this, so every log
 * line has the same layout.
 */
UDA_LOG_DEPRECATED LIBRARY_API void udaLogLine(LOG_LEVEL mode, const char* file, int line, const char* fmt, ...);
#endif // UDA_NO_GLOBAL_DIAGNOSTICS

#ifdef __cplusplus
}
#endif

#endif // UDA_LOGGING_IDAMLOG_H
