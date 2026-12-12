#pragma once

#ifndef UDA_CLIENT_UPDATESELECTPARMS_H
#define UDA_CLIENT_UPDATESELECTPARMS_H

#include <ctime>
#include <clientserver/export.h>

#ifndef _WIN32
#  include <sys/select.h>
#else
#  include <winsock2.h>
#endif

// Unused since 2.10 (the client reads its blocking socket directly, with no waiting loop); kept for API/ABI compatibility.
void udaUpdateSelectParms(int fd, fd_set* rfds, struct timeval* tv);

#endif // UDA_CLIENT_UPDATESELECTPARMS_H
