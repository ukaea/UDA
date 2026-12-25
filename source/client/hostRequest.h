#ifndef UDA_CLIENT_HOSTREQUEST_H
#define UDA_CLIENT_HOSTREQUEST_H

// Internal to the client library: not installed, not exported

#include "cancelInternal.h" // UDA_CLIENT_INTERNAL

// Set the host in the environment. What was asked for with the previous one (TLS, by an SSL:// prefix or a host list
// entry) no longer holds. The next request opens a connection if `reconnect` is set, if the name is another one, or if
// the prefix had been used, as the open connection may then not be what the new host asks for. Another thread may be
// opening a connection meanwhile. In connection.cpp
UDA_CLIENT_INTERNAL void setHost(const char* host, bool reconnect);

#endif // UDA_CLIENT_HOSTREQUEST_H
