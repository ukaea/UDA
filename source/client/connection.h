#pragma once

#ifndef UDA_CLIENT_CONNECTION_H
#define UDA_CLIENT_CONNECTION_H

#include <clientserver/socketStructs.h>
#include <clientserver/udaStructs.h>
#include <clientserver/export.h>

#include "closedown.h"

#ifdef __cplusplus
extern "C" {
#endif

int connectionOpen();
// Abort the current server session; see udaCancelAPI(). Thread- and async-signal-safe.
int cancelConnection();
// Request thread: cancelConnection() acts only between setGetScopeActive(1) and setGetScopeActive(0),
// which idamGetAPI/idamGetBatchAPI set around their fetch.
void setGetScopeActive(int active);
// Request thread only: true once cancelConnection() has aborted the current session.
int connectionCancelled();
// Request thread only: true if cancelConnection() has aborted a session since this get began, even if the request has
// since closed that session and opened another.
int cancelSentSinceGetStart();
// For tests: called by the request thread of a get while it is cancellable, before it uses a session (stage 1, before the
// request closes a session that a cancel aborted; stage 2, before it checks the age of the session it has).
typedef void (*GetStartHook)(int stage);
LIBRARY_API void setGetStartHook(GetStartHook hook);
void runGetStartHook(int stage);
// Child of fork() only: cancelConnection() no longer acts on the inherited connection.
void forgetConnectionAfterFork();
// True if `socket` is an open connection in the client's socket list. A closed record does not count, but a
// descriptor number that was reused by another open connection does.
int isOpenSocket(int socket);
int reconnect(ENVIRONMENT* environment, XDR** client_input, XDR** client_output, time_t* tv_server_start,
                          int* user_timeout);
int createConnection(XDR* client_input, XDR* client_output, time_t *tv_server_start, int user_timeout, int client_version);
LIBRARY_API void closeAllConnections();
void closeConnection(ClosedownType type);

// Close all open connections except the current one (used when a new TLS connection replaces the shared TLS and XDR state)
void closeOtherConnections();

int clientWriteout(void* iohandle, char* buf, int count);
int clientReadin(void* iohandle, char* buf, int count);

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENT_CONNECTION_H
