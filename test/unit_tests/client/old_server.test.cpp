// The client against a server it plays itself: a child process on a port the system assigns, which answers every request
// with one block, written as a release older than 2.10 writes it. It covers which replies the client refuses as a whole,
// and with which error.
#include <catch2/catch_test_macros.hpp>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>
#include <clientserver/compressDimInternal.h>
#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

#include <arpa/inet.h>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr int OLD = UDA_PROTOCOL_2_10 - 1;
constexpr int OWN = UDA_PROTOCOL_2_10;      // the client starts every connection in its own version

int read_socket(void* fd, void* buffer, int n)
{
    const auto got = read(*static_cast<int*>(fd), buffer, static_cast<size_t>(n));
    return got > 0 ? static_cast<int>(got) : -1;
}

int write_socket(void* fd, void* buffer, int n)
{
    return static_cast<int>(write(*static_cast<int*>(fd), buffer, static_cast<size_t>(n)));
}

void make_stream(XDR* x, int* fd, enum xdr_op op)
{
#if defined(__APPLE__) || defined(__TIRPC__)
    xdrrec_create(x, 0, 0, reinterpret_cast<char*>(fd), reinterpret_cast<int (*)(void*, void*, int)>(read_socket),
                  reinterpret_cast<int (*)(void*, void*, int)>(write_socket));
#else
    xdrrec_create(x, 0, 0, reinterpret_cast<char*>(fd), reinterpret_cast<int (*)(char*, char*, int)>(read_socket),
                  reinterpret_cast<int (*)(char*, char*, int)>(write_socket));
#endif
    x->x_op = op;
}

int message(XDR* x, int id, int direction, void* record, int version)
{
    int server_version = 0;
    return direction == XDR_RECEIVE && id == UDA_PROTOCOL_SERVER_BLOCK
           ? protocol2_serv(x, id, direction, nullptr, nullptr, nullptr, record, version, nullptr, 0, 0, &server_version)
           : protocol2(x, id, direction, nullptr, nullptr, nullptr, record, version, nullptr, 0, 0);
}

// One block per request. For "negative" it has a negative LONG coordinate, for any other signal only positive ones.
void send_results(XDR* out, const REQUEST_BLOCK& requests, int version)
{
    const int count = requests.num_requests;
    std::vector<std::vector<long>> axes(count, {9, 5, 7});
    std::vector<DIMS> dims(count);
    std::vector<DATA_BLOCK> blocks(count);
    std::vector<int> data(3, 1);
    for (int i = 0; i < count; ++i) {
        if (strstr(requests.requests[i].signal, "negative") != nullptr) {
            axes[i][1] = -5;
        }
        initDimBlock(&dims[i]);
        dims[i].data_type = UDA_TYPE_LONG;
        dims[i].dim_n = 3;
        dims[i].dim = reinterpret_cast<char*>(axes[i].data());
        initDataBlock(&blocks[i]);
        blocks[i].data_type = UDA_TYPE_INT;
        blocks[i].data_n = 3;
        blocks[i].data = reinterpret_cast<char*>(data.data());
        blocks[i].rank = 1;
        blocks[i].dims = &dims[i];
    }
    DATA_BLOCK_LIST list{};
    list.count = count;
    list.data = blocks.data();
    CacheDimScope as_an_older_server;       // which sends a negative LONG as it is, to any client
    message(out, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, &list, version);
}

void serve(int connection, int version)
{
    XDR in;
    XDR out;
    make_stream(&in, &connection, XDR_DECODE);
    make_stream(&out, &connection, XDR_ENCODE);
    CLIENT_BLOCK client;
    initClientBlock(&client, 0, "");
    SERVER_BLOCK server;
    initServerBlock(&server, version);
    if (xdrrec_skiprecord(&in) && message(&in, UDA_PROTOCOL_CLIENT_BLOCK, XDR_RECEIVE, &client, OWN) == 0 &&
        message(&out, UDA_PROTOCOL_SERVER_BLOCK, XDR_SEND, &server, OWN) == 0 && xdrrec_endofrecord(&out, 1)) {
        while (xdrrec_skiprecord(&in)) {
            REQUEST_BLOCK requests{};
            if (message(&in, UDA_PROTOCOL_CLIENT_BLOCK, XDR_RECEIVE, &client, version) != 0 ||
                message(&in, UDA_PROTOCOL_REQUEST_BLOCK, XDR_RECEIVE, &requests, version) != 0) {
                break;
            }
            // An older server that finds an error with code 0 reports it, and then sends the data all the same
            const bool zero_code = strcmp(requests.requests[0].signal, "zero code") == 0;
            UDA_ERROR_STACK& errors = server.idamerrorstack;
            errors.nerrors = zero_code ? 1 : 0;
            if (zero_code) {
                errors.idamerror[0] = UDA_ERROR{};
                errors.idamerror[0].type = UDA_CODE_ERROR_TYPE;
                strcpy(errors.idamerror[0].location, "plugin");
                strcpy(errors.idamerror[0].msg, "error with code 0");
            }
            if (message(&out, UDA_PROTOCOL_SERVER_BLOCK, XDR_SEND, &server, version) != 0) {
                break;
            }
            send_results(&out, requests, version);
            if (!xdrrec_endofrecord(&out, 1)) {
                break;
            }
            for (int i = 0; zero_code && i < 3; ++i) {      // structured data follow in records of their own
                send_results(&out, requests, version);
                xdrrec_endofrecord(&out, 1);
            }
        }
    }
    xdr_destroy(&in);
    xdr_destroy(&out);
}

class Server
{
  public:
    Server()
    {
        const int listener = socket(AF_INET, SOCK_STREAM, 0);
        REQUIRE(listener >= 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(address);
        REQUIRE(bind(listener, reinterpret_cast<sockaddr*>(&address), length) == 0);
        REQUIRE(listen(listener, 8) == 0);
        REQUIRE(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port_ = ntohs(address.sin_port);
        child_ = fork();
        REQUIRE(child_ >= 0);
        if (child_ == 0) {
            signal(SIGPIPE, SIG_IGN);
            alarm(60);      // never outlive a test that hangs
            for (;;) {
                const int connection = accept(listener, nullptr, nullptr);
                if (connection < 0) {
                    _exit(1);
                }
                serve(connection, OLD);
                close(connection);
            }
        }
        close(listener);
    }
    ~Server()
    {
        kill(child_, SIGKILL);
        waitpid(child_, nullptr, 0);
    }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    int get(const char* signal) const { return idamGetAPIWithHost(signal, "", "127.0.0.1", port_); }
    int get_batch(std::vector<const char*> signals, int* handles) const
    {
        std::vector<const char*> sources(signals.size(), "");
        return idamGetBatchAPIWithHost(signals.data(), sources.data(), static_cast<int>(signals.size()), handles,
                                       "127.0.0.1", port_);
    }

  private:
    int port_ = 0;
    pid_t child_ = -1;
};

struct Env {
    Env()
    {
        setenv("UDA_MAX_SOCKET_DELAY", "1", 1);
        setenv("UDA_MAX_SOCKET_ATTEMPTS", "1", 1);
        setenv("UDA_LOG_LEVEL", "NONE", 1);
    }
} env;

long coordinate(int handle) { return reinterpret_cast<const long*>(getIdamDimData(handle, 0))[1]; }

void check_refused()
{
    CHECK(getIdamServerErrorStackRecordCode(0) == UDA_AMBIGUOUS_LONG);
    CHECK(std::string(getIdamServerErrorStackRecordMsg(0)).find("server version 2.10.1 or later") != std::string::npos);
}

} // namespace

TEST_CASE("a get refuses an uncertain LONG dimension from an older server", "[client][native_long]")
{
    Server server;
    const int good = server.get("positive");
    REQUIRE(good >= 0);
    CHECK(getIdamErrorCode(good) == 0);
    CHECK(coordinate(good) == 5);

    CHECK(server.get("negative") == -UDA_AMBIGUOUS_LONG);
    check_refused();

    const int next = server.get("positive");
    REQUIRE(next >= 0);
    CHECK(coordinate(next) == 5);
}

TEST_CASE("a batch refuses an uncertain LONG dimension from an older server", "[client][native_long]")
{
    Server server;
    int handles[2] = {-1, -1};
    REQUIRE(server.get_batch({"positive", "positive"}, handles) == 0);
    CHECK(coordinate(handles[1]) == 5);
    for (const auto& signals : {std::vector<const char*>{"negative", "positive"}, {"positive", "negative"}}) {
        CHECK(server.get_batch(signals, handles) < 0);
        check_refused();
    }
}

TEST_CASE("an error with code 0 from an older server does not break the next request", "[client]")
{
    Server server;
    CHECK(server.get("positive") >= 0);
    CHECK(server.get("zero code") == ERROR_CONDITION_UNKNOWN);
    CHECK(std::string(getIdamServerErrorStackRecordMsg(0)) == "error with code 0");

    const int next = server.get("positive");
    REQUIRE(next >= 0);
    CHECK(coordinate(next) == 5);
}
