// The state of a connection (the protocol version agreed with its server, the server's version, the time of its last use and
// the timeout) when the same server is set again, and when the client goes to another server and comes back.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <client/accAPI.h>
#include <client/connection.h>
#include <client/getEnvironment.h>
#include <client/udaClient.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ctime>

namespace {

// Only accepts connections: what a handshake would agree is put into the environment by the test
class Listener
{
  public:
    Listener() : fd_(socket(AF_INET, SOCK_STREAM, 0))
    {
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;    // assigned by the system
        socklen_t length = sizeof(address);
        REQUIRE(bind(fd_, reinterpret_cast<sockaddr*>(&address), length) == 0);
        REQUIRE(listen(fd_, 4) == 0);
        REQUIRE(getsockname(fd_, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port = ntohs(address.sin_port);
    }
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;
    ~Listener() { close(fd_); }
    int port = 0;

  private:
    int fd_;
};

const int CLIENT_VERSION = 10, AGREED_VERSION = 9, SERVER_VERSION = 7, TIMEOUT_AT_OPENING = 600, TIMEOUT_SET_LATER = 30;

} // namespace

TEST_CASE("The state of a connection is kept when its server is set again", "[same_server]")
{
    const bool other_server_between = GENERATE(false, true);
    CAPTURE(other_server_between);

    closeAllConnections();
    Listener server, other;
    ENVIRONMENT* environment = getIdamClientEnvironment();
    XDR input = {}, output = {};
    XDR *in = &input, *out = &output;
    time_t last_use = time(nullptr) - 100;
    int timeout = TIMEOUT_AT_OPENING;

    putIdamServer("127.0.0.1", server.port);
    REQUIRE(createConnection(in, out, &last_use, timeout, CLIENT_VERSION) == 0);
    const int socket = getIdamServerSocket();

    // The handshake and a request
    environment->protocol_version = AGREED_VERSION;
    environment->server_version = SERVER_VERSION;
    const time_t now = last_use = time(nullptr);
    timeout = TIMEOUT_SET_LATER;

    if (other_server_between) {
        putIdamServer("127.0.0.1", other.port);
        REQUIRE(reconnect(environment, &in, &out, &last_use, &timeout) == 0);
        CHECK_FALSE(connectionOpen());
        REQUIRE(createConnection(in, out, &last_use, timeout, CLIENT_VERSION) == 0);
        CHECK(getIdamServerSocket() != socket);
        last_use = now + 50;
        timeout = TIMEOUT_AT_OPENING;
    }
    for (int i = 0; i < 3; ++i) {
        putIdamServer("127.0.0.1", server.port);
        REQUIRE(reconnect(environment, &in, &out, &last_use, &timeout) == 0);
        CAPTURE(i);
        CHECK(getIdamServerSocket() == socket);
        CHECK(environment->protocol_version == AGREED_VERSION);
        CHECK(environment->server_version == SERVER_VERSION);
        CHECK(last_use == now);
        CHECK(timeout == TIMEOUT_SET_LATER);
        CHECK(in == &input);
        CHECK(out == &output);
    }
    closeAllConnections();
}
