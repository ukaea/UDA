#ifndef UDA_CLIENT_LOCALERRORS_H
#define UDA_CLIENT_LOCALERRORS_H

#include <clientserver/errorLog.h>

#include "accAPI.h"

// Internal to the client library: not installed.

// For a call that fails before anything is sent: make the errors it recorded the ones the error accessors report
// (getIdamErrorCode and getIdamErrorMsg on the returned code), not those of an earlier server reply.
inline void publishLocalErrors()
{
    UDA_ERROR_STACK* stack = getUdaServerErrorStack();
    stack->nerrors = 0;
    concatUdaError(stack);
    closeUdaError();
}

#endif // UDA_CLIENT_LOCALERRORS_H
