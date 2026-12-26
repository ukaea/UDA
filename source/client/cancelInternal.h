#pragma once

#ifndef UDA_CLIENT_CANCEL_INTERNAL_H
#define UDA_CLIENT_CANCEL_INTERNAL_H

// Client-internal cancel support. Not installed, and hidden from the shared libraries' exported symbols: the
// functions can be called from anywhere inside the client, and from a test that links the static client library.

// Not on Windows: a DLL exports only what is marked for export, and MinGW's GCC rejects the attribute there.
#if (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)
#  define UDA_CLIENT_INTERNAL __attribute__((visibility("hidden")))
#else
#  define UDA_CLIENT_INTERNAL
#endif

// Request thread only: true if cancelConnection() has aborted a session since this get began, even if the request has
// since closed that session and opened another. False when no get is in flight.
UDA_CLIENT_INTERNAL int cancelSentSinceGetStart();

// For tests: called by the request thread of a get while it is cancellable, before it uses a session (stage 1, before the
// request closes a session that a cancel aborted; stage 2, after the session it will use has been settled by
// reconnect(), before it checks the age of that session; stage 3, within reconnect(), when it has chosen an open connection
// and before the environment names the server of that connection).
typedef void (*GetStartHook)(int stage);
UDA_CLIENT_INTERNAL void setGetStartHook(GetStartHook hook);
UDA_CLIENT_INTERNAL void runGetStartHook(int stage);

#endif // UDA_CLIENT_CANCEL_INTERNAL_H
