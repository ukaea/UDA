#include "serverAdopt.h"

#include <cerrno>

#ifndef _WIN32
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <sys/socket.h>
#else
#  include <winsock2.h>
#  include <ws2tcpip.h>
#endif

extern int serverSocket; // writer.cpp

void serverAdoptConnection()
{
    const int saved_errno = errno;
    int on = 1;
    // Failure (ENOTSOCK, ENOPROTOOPT, EOPNOTSUPP, EINVAL, ...) just means this is not a TCP socket.
    (void)setsockopt(serverSocket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
    errno = saved_errno;
}
