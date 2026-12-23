#include "serverStartup.h"

#include <cstdlib>
#include <cerrno>
#include <string>

#include <logging/logging.h>
#include <clientserver/errorLog.h>

#include "getServerEnvironment.h"
#include <authentication/auth_log.h>
#include <authentication/refusal_log.h>

int startup()
{
    //----------------------------------------------------------------
    // Read Environment Variable Values (Held in a Global Structure)

    const ENVIRONMENT* environment = getServerEnvironment();

    //---------------------------------------------------------------
    // Open the Log Files

    udaSetLogLevel((LOG_LEVEL)environment->loglevel);

    if (environment->loglevel <= UDA_LOG_ACCESS) {
        char cmd[STRING_LENGTH];
        snprintf(cmd, STRING_LENGTH, "mkdir -p %s 2>/dev/null", environment->logdir);
        if (system(cmd) != 0) {
            UDA_THROW_ERROR(999, "mkdir command failed");
        }

        errno = 0;
        std::string log_file = std::string{ environment->logdir } + "Access.log";
        FILE* accout = fopen(log_file.c_str(), environment->logmode);

        if (errno != 0) {
            addIdamError(UDA_SYSTEM_ERROR_TYPE, "startup", errno, "Access Log: ");
            if (accout != nullptr) {
                fclose(accout);
            }
        } else {
            udaSetLogFile(UDA_LOG_ACCESS, accout);
        }
    }

    if (environment->loglevel <= UDA_LOG_ERROR) {
        errno = 0;
        std::string log_file = std::string{ environment->logdir } + "Error.log";
        FILE* errout = fopen(log_file.c_str(), environment->logmode);

        if (errno != 0) {
            addIdamError(UDA_SYSTEM_ERROR_TYPE, "startup", errno, "Error Log: ");
            if (errout != nullptr) {
                fclose(errout);
            }
        } else {
            udaSetLogFile(UDA_LOG_ERROR, errout);
        }
    }

    if (environment->loglevel <= UDA_LOG_WARN) {
        errno = 0;
        std::string log_file = std::string{ environment->logdir } + "DebugServer.log";
        FILE* dbgout = fopen(log_file.c_str(), environment->logmode);

        if (errno != 0) {
            addIdamError(UDA_SYSTEM_ERROR_TYPE, "startup", errno, "Debug Log: ");
            if (dbgout != nullptr) {
                fclose(dbgout);
            }
        } else {
            udaSetLogFile(UDA_LOG_WARN, dbgout);
            udaSetLogFile(UDA_LOG_DEBUG, dbgout);
            udaSetLogFile(UDA_LOG_INFO, dbgout);
        }
    }

    // auth.log is diagnostic, so it follows the debug log level.
    if (environment->loglevel < UDA_LOG_NONE) {
        openAuthLog(environment->logdir, environment->logmode);
    }

    // refused_requests.log is an audit trail, not a log level. It is opened regardless of
    // UDA_LOG, so that turning down debug logging in production does not silently switch
    // off the record of refused connections. It appends; it is never truncated.
    uda::authentication::open_refusal_log(environment->logdir);

    printServerEnvironment(environment);

    return 0;
}
