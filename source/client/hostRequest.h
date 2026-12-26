#ifndef UDA_CLIENT_HOSTREQUEST_H
#define UDA_CLIENT_HOSTREQUEST_H

// Internal to the client library: not installed. All in connection.cpp

#include <stddef.h>

#include <clientserver/export.h>

#include "cancelInternal.h" // UDA_CLIENT_INTERNAL

// Set the host in the environment, and the port if it is not null. What was asked for with the previous host (TLS, by an
// SSL:// prefix or a host list entry) no longer holds. The next request uses another connection if a port is given, if
// the name is another one, or if the prefix had been used, as the open connection may then not be what the new host asks
// for. Another thread may be opening a connection meanwhile.
UDA_CLIENT_INTERNAL void setHost(const char* host, const int* port);

// Set only the port. The next request uses another connection if it is another port.
UDA_CLIENT_INTERNAL void setPort(int port);

// Whether a thread may go on with the connection it used last: if it is still open and, when it uses TLS or TLS is asked
// for now, if it is what is asked for now. Between servers without TLS, each thread keeps its own connection.
UDA_CLIENT_INTERNAL bool mayReturnToConnection(int socket);

// Exported for pyuda only, and not declared in an installed header: the server with which a client in another process
// connects as this one does. Its name has an SSL:// prefix if this client uses TLS because of the host.
// Returns 0, or -1, with nothing written, if an argument is null or the buffer is too small.
extern "C" LIBRARY_API int udaServerForNewProcess(char* host, size_t host_size, int* port);

#endif // UDA_CLIENT_HOSTREQUEST_H
