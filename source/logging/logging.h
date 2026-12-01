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

#if defined(UDA_COMMON_BUILD)
// Code built for the plugin support library has no logger of its own. Shared code that should log takes a UDA_DIAGNOSTICS context
// (UDA_DIAG_LOG in clientserver/udaDiagnostics.h); any remaining UDA_LOG trace compiles to nothing, while its
// arguments still count as used.
static inline void udaLogDiscard(int level, const char* fmt, ...) { (void)level; (void)fmt; }
#  define UDA_LOG(LEVEL, FMT, ...) do { if (0) { udaLogDiscard(LEVEL, FMT, ##__VA_ARGS__); } } while (0)
#else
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

#ifndef UDA_COMMON_BUILD

LIBRARY_API void udaSetLogLevel(LOG_LEVEL level);
LIBRARY_API LOG_LEVEL udaGetLogLevel();
LIBRARY_API void udaCloseLogging();
LIBRARY_API void udaSetLogFile(LOG_LEVEL mode, FILE* file);
LIBRARY_API void udaLogWithFunc(LOG_LEVEL mode, logFunc func);
LIBRARY_API void udaLog(LOG_LEVEL mode, const char* fmt, ...);

/**
 * Write a log message in the standard layout, "<local time>, <file>:<line> >> <message>", with file reduced to its
 * base name. UDA_LOG and the client and server diagnostics and plugin log sinks all write through this, so every log
 * line has the same layout.
 */
LIBRARY_API void udaLogLine(LOG_LEVEL mode, const char* file, int line, const char* fmt, ...);
#endif // UDA_COMMON_BUILD

#ifdef __cplusplus
}
#endif

#endif // UDA_LOGGING_IDAMLOG_H
