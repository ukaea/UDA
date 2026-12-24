// A reply has to hold a data block for each request, and the hierarchical data that a block announces. The server here is
// a child process that answers as it is told to, over the protocol of a 2.9 server (10).
#include <catch2/catch_test_macros.hpp>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>
#include <clientserver/initStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>
#include <structures/struct.h>

#include <arpa/inet.h>
#include <csignal>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

constexpr int PROTOCOL = 10;

int read_socket(void* handle, void* buffer, int size)
{
    const auto n = ::read(*static_cast<int*>(handle), buffer, static_cast<size_t>(size));
    return n > 0 ? static_cast<int>(n) : -1;
}

int write_socket(void* handle, void* buffer, int size)
{
    return static_cast<int>(::write(*static_cast<int*>(handle), buffer, static_cast<size_t>(size)));
}

void create_stream(XDR* xdrs, int* fd, enum xdr_op op)
{
#if defined(__APPLE__) || defined(__TIRPC__)
    using Callback = int (*)(void*, void*, int);
#else
    using Callback = int (*)(char*, char*, int);
#endif
    xdrrec_create(xdrs, 4096, 4096, reinterpret_cast<char*>(fd), reinterpret_cast<Callback>(read_socket),
                  reinterpret_cast<Callback>(write_socket));
    xdrs->x_op = op;
}

char document[] = "<a>text</a>";

// What each request is answered with
struct Reply
{
    int blocks = 1;
    bool xml = false;     // an XML document rather than an integer
    int broken = -1;      // the block whose document cannot be read
    bool marked = false;  // an integer that is marked as structured data
};

// Answers one connection until the client closes it
void serve(int fd, const Reply& reply)
{
    const int blocks = reply.blocks;
    XDR in, out;
    create_stream(&in, &fd, XDR_DECODE);
    create_stream(&out, &fd, XDR_ENCODE);
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    const auto exchange = [&](XDR* xdrs, int id, int direction, void* what) {
        return protocol2(xdrs, id, direction, nullptr, nullptr, nullptr, what, PROTOCOL, &structs, 0,
                         UDA_MALLOC_SOURCE_NONE) == 0;
    };
    CLIENT_BLOCK client;
    SERVER_BLOCK server;
    initServerBlock(&server, PROTOCOL);
    initClientBlock(&client, PROTOCOL, "");
    if (!xdrrec_skiprecord(&in) || !exchange(&in, UDA_PROTOCOL_CLIENT_BLOCK, XDR_RECEIVE, &client) ||
        !exchange(&out, UDA_PROTOCOL_SERVER_BLOCK, XDR_SEND, &server) || !xdrrec_endofrecord(&out, 1)) {
        return;
    }
    while (xdrrec_skiprecord(&in)) {
        REQUEST_BLOCK requests;
        initRequestBlock(&requests);
        if (!exchange(&in, UDA_PROTOCOL_CLIENT_BLOCK, XDR_RECEIVE, &client) ||
            !exchange(&in, UDA_PROTOCOL_REQUEST_BLOCK, XDR_RECEIVE, &requests)) {
            return;
        }
        int value = 7;
        std::vector<DATA_BLOCK> data(static_cast<size_t>(blocks) + 1);
        for (auto& block : data) {
            initDataBlock(&block);
            block.data_type = UDA_TYPE_INT;
            block.data_n = 1;
            block.data = reinterpret_cast<char*>(&value);
            if (reply.marked) {
                block.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
                block.opaque_count = 1;
            }
            if (reply.xml) {
                block.data_type = UDA_TYPE_COMPOUND;
                block.opaque_type = UDA_OPAQUE_TYPE_XML_DOCUMENT;
                block.opaque_count = sizeof(document);
                block.opaque_block = document;
            }
        }
        DATA_BLOCK_LIST list = {blocks, data.data()};
        if (!exchange(&out, UDA_PROTOCOL_SERVER_BLOCK, XDR_SEND, &server) ||
            !exchange(&out, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, &list) || !xdrrec_endofrecord(&out, 1)) {
            return;
        }
        for (int i = 0; reply.xml && i < blocks; ++i) {
            int too_long = 1000;    // more than was announced
            if (i != reply.broken ? !exchange(&out, UDA_PROTOCOL_META, XDR_SEND, &data[i])
                                  : !xdr_int(&out, &too_long) || !xdrrec_endofrecord(&out, 1)) {
                return;
            }
        }
    }
}

class Server
{
  public:
    // The first connection is answered with `first`, and later ones with `then`
    explicit Server(const Reply& first, const Reply& then = {})
    {
        const int listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;    // assigned by the system
        socklen_t length = sizeof(address);
        REQUIRE(bind(listener, reinterpret_cast<sockaddr*>(&address), length) == 0);
        REQUIRE(listen(listener, 1) == 0);
        REQUIRE(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port_ = ntohs(address.sin_port);
        pid_ = fork();
        REQUIRE(pid_ >= 0);
        if (pid_ == 0) {
            alarm(30);
            for (bool is_first = true;; is_first = false) {
                const int fd = accept(listener, nullptr, nullptr);
                if (fd < 0) _exit(0);
                serve(fd, is_first ? first : then);
                close(fd);
            }
        }
        close(listener);
    }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    ~Server()
    {
        kill(pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
    }
    int port() const { return port_; }

  private:
    int port_ = 0;
    pid_t pid_ = -1;
};

int get_two(const Server& server, int* handles)
{
    const char* signals[] = {"HELP::ping()", "HELP::ping()"};
    const char* sources[] = {"", ""};
    return idamGetBatchAPIWithHost(signals, sources, 2, handles, "127.0.0.1", server.port());
}

} // namespace

TEST_CASE("a reply with a data block for each request is received", "[reply-count]")
{
    int handles[2] = {-1, -1};
    REQUIRE(get_two(Server({2}), handles) == 0);
    for (const int handle : handles) {
        REQUIRE(handle >= 0);
        CHECK(*reinterpret_cast<int*>(getIdamData(handle)) == 7);
    }
}

TEST_CASE("a reply with fewer data blocks than requests is an error", "[reply-count]")
{
    for (const int blocks : {0, 1}) {
        int handles[2] = {-1, -1};
        CHECK(get_two(Server({blocks}), handles) != 0);
    }
}

TEST_CASE("the hierarchical data of each data block is received", "[reply-count]")
{
    int handles[2] = {-1, -1};
    REQUIRE(get_two(Server({2, true}), handles) == 0);
    for (const int handle : handles) {
        REQUIRE(handle >= 0);
        CHECK(getIdamErrorCode(handle) == 0);
        const DATA_BLOCK* block = getIdamDataBlock(handle);
        REQUIRE(block->opaque_block != nullptr);
        CHECK(std::strcmp(static_cast<const char*>(block->opaque_block), document) == 0);
        udaFree(handle);
    }
}

TEST_CASE("hierarchical data that cannot be received is an error of the call", "[reply-count]")
{
    const Server server({1, true, 0});
    const int handle = idamGetAPIWithHost("HELP::ping()", "", "127.0.0.1", server.port());
    INFO("handle " << handle << ", its error " << getIdamErrorCode(handle) << " " << getIdamErrorMsg(handle));
    REQUIRE(handle < 0);
    CHECK(getIdamErrorCode(handle) != 0);

    // The connection was not in step: the next request makes a new one
    const int next = idamGetAPIWithHost("HELP::ping()", "", "127.0.0.1", server.port());
    REQUIRE(next >= 0);
    CHECK(getIdamErrorCode(next) == 0);
    CHECK(*reinterpret_cast<int*>(getIdamData(next)) == 7);
    udaFree(next);
}

TEST_CASE("a batch in which the hierarchical data of one request cannot be received is an error", "[reply-count]")
{
    for (const int broken : {0, 1}) {
        CAPTURE(broken);
        const Server server({2, true, broken}, {2, true});
        int handles[2] = {-1, -1};
        CHECK(get_two(server, handles) != 0);

        // What is left of the reply is not read: the connection was closed, and the next request makes a new one
        REQUIRE(get_two(server, handles) == 0);
        for (const int handle : handles) {
            REQUIRE(handle >= 0);
            CHECK(getIdamErrorCode(handle) == 0);
            const DATA_BLOCK* block = getIdamDataBlock(handle);
            REQUIRE(block->opaque_block != nullptr);
            CHECK(std::strcmp(static_cast<const char*>(block->opaque_block), document) == 0);
            udaFree(handle);
        }
    }
}

TEST_CASE("data of another type is not read as structured data, whatever its marker says", "[reply-count]")
{
    Reply reply;
    reply.marked = true;
    const Server server(reply);
    const int handle = idamGetAPIWithHost("HELP::ping()", "", "127.0.0.1", server.port());
    REQUIRE(handle >= 0);
    CHECK(getIdamErrorCode(handle) == 0);
    CHECK(*reinterpret_cast<int*>(getIdamData(handle)) == 7);
    CHECK(getIdamDataOpaqueType(handle) == UDA_OPAQUE_TYPE_UNKNOWN);
    CHECK(getIdamDataTree(handle) == nullptr);
    CHECK(setIdamDataTree(handle) == 0);
    udaFree(handle);
}

TEST_CASE("structured data that was not received has no tree, definitions or heap log", "[reply-count]")
{
    const int handle = udaGetNewDataHandle();
    REQUIRE(handle >= 0);
    DATA_BLOCK* block = getIdamDataBlock(handle);
    int value = 7;
    block->data_type = UDA_TYPE_COMPOUND;
    block->data = reinterpret_cast<char*>(&value);
    block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    REQUIRE(block->opaque_block == nullptr);
    CHECK(setIdamDataTree(handle) == 0);
    CHECK(getIdamDataTree(handle) == nullptr);
    CHECK(getIdamUserDefinedType(handle) == nullptr);
    CHECK(getIdamUserDefinedTypeList(handle) == nullptr);
    CHECK(getIdamLogMallocList(handle) == nullptr);
    udaFree(handle);    // which leaves the data to its owner
}
