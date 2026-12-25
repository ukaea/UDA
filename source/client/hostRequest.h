#ifndef UDA_CLIENT_HOSTREQUEST_H
#define UDA_CLIENT_HOSTREQUEST_H

// Internal to the client library: not installed, not exported

#include "cancelInternal.h" // UDA_CLIENT_INTERNAL

// A host has been set: what was asked for with the previous one (TLS, by an SSL:// prefix or a host list entry) no
// longer holds. Returns true if the prefix had been used, so that the open connection may not be what the new host asks
// for. In connection.cpp
UDA_CLIENT_INTERNAL bool forgetHostRequest();

#endif // UDA_CLIENT_HOSTREQUEST_H
