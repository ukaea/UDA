// A connection that is made at a later attempt is used, for the server that was asked for. This program's connect() refuses
// as often as a test says and then succeeds. As the real one, it leaves errno alone when it does, and refuses to connect again.
#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <client/accAPI.h>
#include <client/connection.h>
#include <client/getEnvironment.h>
#include <clientserver/errorLog.h>

namespace {

int refusals = 0;
std::vector<int> ports; // Of each attempt
int connected_port = 0;

} // namespace

extern "C" int connect(int, const struct sockaddr* address, socklen_t)
{
    const int port = ntohs(reinterpret_cast<const struct sockaddr_in*>(address)->sin_port);
    ports.push_back(port);
    if (port == connected_port) {
        errno = EISCONN;
        return -1;
    }
    if (refusals > 0) {
        --refusals;
        errno = ECONNREFUSED;
        return -1;
    }
    connected_port = port;
    return 0;
}

TEST_CASE("A connection made after refused attempts is used", "[connect_retry]")
{
    setenv("UDA_MAX_SOCKET_DELAY", "0", 1);
    setenv("UDA_MAX_SOCKET_ATTEMPTS", "3", 1);

    std::string second_host;
    SECTION("without a second host") {}
    SECTION("with a second host") { second_host = "127.0.0.2"; }

    closeAllConnections();
    initUdaErrorStack();
    putIdamServer("127.0.0.1", 1111);
    ENVIRONMENT* environment = getIdamClientEnvironment();
    second_host.copy(environment->server_host2, second_host.size());
    environment->server_host2[second_host.size()] = '\0';
    environment->server_port2 = 2222;

    refusals = 2; // The first attempt, and the first of the three that follow it
    ports.clear();
    connected_port = 0;
    XDR input{};
    XDR output{};
    time_t started = 0;
    const int result = createConnection(&input, &output, &started, 0, 0);
    const int left_in_errno = errno;
    CHECK(result == 0);
    CHECK(left_in_errno == 0); // Otherwise a later failure can be logged as "connection refused"
    CHECK(connectionOpen());
    CHECK(ports == std::vector<int>{1111, 1111, 1111});
    CHECK(std::string(getIdamServerHost()) == "127.0.0.1");
    CHECK(getIdamServerPort() == 1111);
    closeAllConnections();
}
