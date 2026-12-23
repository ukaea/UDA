// Several put requests in one message, through a real server: the plugin function of each is given the data put with it.
// The server is started here for the one connection, on a port the system assigns.
#include <catch2/catch_test_macros.hpp>

#include <client/accAPI.h>
#include <client/makeClientRequestBlock.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>
#include <client/udaPutAPI.h>
#include <clientserver/allocData.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <structures/struct.h>

#include <arpa/inet.h>
#include <csignal>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

const char* required(const char* name)
{
    const char* value = std::getenv(name);
    REQUIRE(value != nullptr);
    return value;
}

class Server
{
  public:
    Server()
    {
        const std::string server = required("TEST_SERVER");
        const std::filesystem::path plugin = required("TEST_PLUGIN");
        std::string directory = (std::filesystem::temp_directory_path() / "uda_put_batch_XXXXXX").string();
        REQUIRE(mkdtemp(&directory[0]) != nullptr);
        directory_ = directory;
        const auto registry = directory_ / "plugins.conf";
        std::ofstream(registry) << "TESTPLUGIN, function, testplugin, " << plugin.filename().string()
                                << ", *, 2, 1, 1, test, TESTPLUGIN::test1()\n";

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
            alarm(60);
            const int fd = accept(listener, nullptr, nullptr);
            if (fd < 0) _exit(1);
            dup2(fd, 0);
            dup2(fd, 1);
            const int null = open("/dev/null", O_WRONLY);
            dup2(null, 2);
            setenv("UDA_LOG", directory_.c_str(), 1);
            setenv("UDA_PLUGIN_CONFIG", registry.c_str(), 1);
            setenv("UDA_PLUGIN_DIR", plugin.parent_path().c_str(), 1);
            setenv("UDA_LANDLOCK", "off", 1);    // not a confinement test
            setenv("UDA_SERVER_SSL_AUTHENTICATE", "OFF", 1);
            execl(server.c_str(), server.c_str(), static_cast<char*>(nullptr));
            _exit(1);
        }
        close(listener);
    }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    ~Server()
    {
        kill(pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }
    int port() const { return port_; }

  private:
    std::filesystem::path directory_;
    int port_ = 0;
    pid_t pid_ = -1;
};

using Values = std::vector<int>;

// Sends a request for each item, a put of its values or, when there are none, a get. Returns what each one answered:
// the number of blocks the function was given, then their values
std::vector<Values> send(const std::vector<Values>& items)
{
    const int count = static_cast<int>(items.size());
    std::vector<const char*> signals(items.size(), "TESTPLUGIN::putechotest()");
    std::vector<const char*> sources(items.size(), "");
    REQUEST_BLOCK block;
    initRequestBlock(&block);
    REQUIRE(makeClientRequestBlock(signals.data(), sources.data(), count, &block) == 0);
    for (int i = 0; i < count; ++i) {
        if (items[i].empty()) continue;
        PUTDATA_BLOCK put;
        initIdamPutDataBlock(&put);
        put.data_type = UDA_TYPE_INT;
        put.count = static_cast<unsigned int>(items[i].size());
        put.data = reinterpret_cast<const char*>(items[i].data());
        block.requests[i].put = 1;
        addIdamPutDataBlockList(&put, &block.requests[i].putDataBlockList);
    }
    std::vector<int> handles(items.size(), -1);
    const int err = idamClient(&block, handles.data());
    freeRequestBlock(&block);
    INFO("error " << getIdamErrorMsg(0));
    REQUIRE(err == 0);
    std::vector<Values> answers;
    for (const int handle : handles) {
        REQUIRE(handle >= 0);
        const auto data = reinterpret_cast<const int*>(getIdamData(handle));
        REQUIRE(data != nullptr);
        answers.emplace_back(data, data + getIdamDataNum(handle));
    }
    return answers;
}

} // namespace

TEST_CASE("each put request of a message has its own data", "[put-batch]")
{
    Server server;
    putIdamServer("127.0.0.1", server.port());
    using Answers = std::vector<Values>;

    // On the one connection, so that the server frees each block and goes on to the next
    CHECK(send({{1, 2, 3}}) == Answers{{1, 1, 2, 3}});
    CHECK(send({{1, 2, 3}, {4, 5}}) == Answers{{1, 1, 2, 3}, {1, 4, 5}});
    CHECK(send({{}, {6}}) == Answers{{0}, {1, 6}});
    CHECK(send({{7}, {}}) == Answers{{1, 7}, {0}});
    CHECK(send({{}, {}, {}}) == Answers{{0}, {0}, {0}});
    CHECK(send({{8}, {9}, {10}}) == Answers{{1, 8}, {1, 9}, {1, 10}});
}

TEST_CASE("a structured put without a count or a name reaches the plugin whole", "[put-batch]")
{
    struct PutEcho
    {
        int b;
        unsigned char a;
        int c;
    };
    PutEcho value = {11, 200, 12345};

    USERDEFINEDTYPE type;
    initUserDefinedType(&type);
    std::strcpy(type.name, "PUTECHO");
    type.size = sizeof(PutEcho);
    const auto add = [&type](const char* name, const char* type_name, int atomictype, size_t size, size_t offset) {
        COMPOUNDFIELD field;
        initCompoundField(&field);
        std::strcpy(field.name, name);
        std::strcpy(field.type, type_name);
        field.atomictype = atomictype;
        field.count = 1;
        field.size = static_cast<int>(size);
        field.offset = static_cast<int>(offset);
        field.alignment = static_cast<int>(size);
        addCompoundField(&type, field);
    };
    add("b", "int", UDA_TYPE_INT, sizeof(int), offsetof(PutEcho, b));
    add("a", "unsigned char", UDA_TYPE_UNSIGNED_CHAR, 1, offsetof(PutEcho, a));
    add("c", "int", UDA_TYPE_INT, sizeof(int), offsetof(PutEcho, c));

    // The client keeps these lists for its next put, so they last as long as the program
    static LOGMALLOCLIST mallocs;
    static USERDEFINEDTYPELIST* types = nullptr;
    getInitialUserDefinedTypeList(&types);
    addUserDefinedType(types, type);
    initLogMallocList(&mallocs);
    addNonMalloc(&mallocs, &value, 1, sizeof(PutEcho), "PUTECHO");
    setUserDefinedTypeList(types);
    setLogMallocList(&mallocs);

    PUTDATA_BLOCK put;
    initIdamPutDataBlock(&put);
    put.data_type = UDA_TYPE_COMPOUND;
    put.data = reinterpret_cast<const char*>(&value);
    put.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    put.opaque_count = 1;
    put.opaque_block = findUserDefinedType(types, "PUTECHO", 0);

    Server server;
    putIdamServer("127.0.0.1", server.port());
    const int handle = idamPutAPI("TESTPLUGIN::putechotest()", &put);
    INFO("error " << getIdamErrorMsg(handle));
    REQUIRE(handle >= 0);
    const auto data = reinterpret_cast<const int*>(getIdamData(handle));
    REQUIRE(data != nullptr);
    CHECK(Values(data, data + getIdamDataNum(handle)) == Values{1, 11, 200, 12345});
}
