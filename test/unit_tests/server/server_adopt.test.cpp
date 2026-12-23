// The server adopts the inherited connection (fd 0) on start-up: TCP_NODELAY must be set, and a
// non-TCP fd (pipe, unix socket) must be tolerated without side effects.
#ifndef _WIN32

#include <catch2/catch_test_macros.hpp>

#include <cerrno>

#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <server/serverAdopt.h>

extern int serverSocket; // writer.cpp

namespace {

int nodelay(int fd)
{
    int on = -1;
    socklen_t len = sizeof(on);
    REQUIRE(getsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, &len) == 0);
    return on;
}

} // namespace

TEST_CASE("serverAdoptConnection sets TCP_NODELAY on the accepted connection", "[serverAdopt]")
{
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    REQUIRE(listener >= 0);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    REQUIRE(bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    REQUIRE(listen(listener, 1) == 0);
    socklen_t alen = sizeof(addr);
    REQUIRE(getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &alen) == 0);

    int client = socket(AF_INET, SOCK_STREAM, 0);
    REQUIRE(client >= 0);
    REQUIRE(connect(client, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    int accepted = accept(listener, nullptr, nullptr);
    REQUIRE(accepted >= 0);

    REQUIRE(nodelay(accepted) == 0);
    serverSocket = accepted;
    errno = EAGAIN;
    serverAdoptConnection();
    CHECK(errno == EAGAIN);
    CHECK(nodelay(accepted) != 0);

    serverSocket = 0;
    close(accepted);
    close(client);
    close(listener);
}

TEST_CASE("serverAdoptConnection ignores an fd that is not a TCP socket", "[serverAdopt]")
{
    int p[2];
    REQUIRE(pipe(p) == 0);
    serverSocket = p[0];
    errno = EAGAIN;
    serverAdoptConnection();
    CHECK(errno == EAGAIN);

    int sv[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    serverSocket = sv[0];
    serverAdoptConnection();

    serverSocket = 0;
    close(p[0]);
    close(p[1]);
    close(sv[0]);
    close(sv[1]);
}

#endif // _WIN32
