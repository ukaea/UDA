// One thread sets a server while another goes back to its open connection to a different server: the next request goes to
// the server that was set, and with TLS if that was asked for. setGetStartHook() holds the requesting thread between its
// choice of the open connection and the change of the environment, until the other thread has set its server.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <client/accAPI.h>
#include <client/cancelInternal.h>
#include <client/connection.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>
#include <clientserver/errorLog.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace {

thread_local bool hold = false;
std::atomic<bool> held{false};
std::atomic<bool> server_set{false};

template <typename Condition>
void wait_for(Condition condition, std::chrono::milliseconds limit)
{
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!condition() && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

} // namespace

namespace {

// Called by the client for each request, on the thread that makes it
void hold_at_stage(int stage)
{
    if (stage == 3 && hold) {
        hold = false;
        held = true;
        wait_for([] { return server_set.load(); }, std::chrono::seconds(30));
    }
}

const char* required(const char* name)
{
    const char* value = std::getenv(name);
    REQUIRE(value != nullptr);
    return value;
}

int listen_on_free_port(int& port)
{
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;    // assigned by the system
    socklen_t length = sizeof(address);
    REQUIRE(bind(listener, reinterpret_cast<sockaddr*>(&address), length) == 0);
    REQUIRE(listen(listener, 4) == 0);
    REQUIRE(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0);
    port = ntohs(address.sin_port);
    return listener;
}

// A real server without TLS, for one connection
class PlainServer
{
  public:
    PlainServer()
    {
        const std::string server = required("TEST_SERVER");
        const std::filesystem::path plugin = required("TEST_PLUGIN");
        std::string directory = (std::filesystem::temp_directory_path() / "uda_server_race_XXXXXX").string();
        REQUIRE(mkdtemp(&directory[0]) != nullptr);
        directory_ = directory;
        const auto registry = directory_ / "plugins.conf";
        std::ofstream(registry) << "TESTPLUGIN, function, testplugin, " << plugin.filename().string()
                                << ", *, 2, 1, 1, test, TESTPLUGIN::test1()\n";
        const int listener = listen_on_free_port(port);
        pid_ = fork();
        REQUIRE(pid_ >= 0);
        if (pid_ == 0) {
            alarm(60);
            const int fd = accept(listener, nullptr, nullptr);
            if (fd < 0) _exit(1);
            dup2(fd, 0);
            dup2(fd, 1);
            dup2(open("/dev/null", O_WRONLY), 2);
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
    PlainServer(const PlainServer&) = delete;
    PlainServer& operator=(const PlainServer&) = delete;
    ~PlainServer()
    {
        kill(pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }
    int port = 0;

  private:
    std::filesystem::path directory_;
    pid_t pid_ = -1;
};

// Records how the first connection starts, and closes it
class Recorder
{
  public:
    Recorder() : listener_(listen_on_free_port(port)), thread_([this] { record(); }) {}
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    ~Recorder() { finish(); }

    std::string finish()
    {
        done_ = true;
        if (thread_.joinable()) thread_.join();
        if (listener_ >= 0) close(listener_);
        listener_ = -1;
        return start_;
    }
    int port = 0;

  private:
    void record()
    {
        pollfd waiting = {listener_, POLLIN, 0};
        while (!done_) {
            if (poll(&waiting, 1, 20) <= 0) continue;
            const int fd = accept(listener_, nullptr, nullptr);
            unsigned char first = 0;
            // 0x16 starts a TLS handshake. Without a CA certificate the client gives up before it sends one
            start_ = recv(fd, &first, 1, 0) != 1 || first == 0x16 ? "nothing without TLS" : "no TLS";
            close(fd);
            return;
        }
    }
    int listener_;
    std::atomic<bool> done_{false};
    std::string start_ = "no connection";
    std::thread thread_;
};

// The error code of a request
int request()
{
    const int handle = idamGetAPI("TESTPLUGIN::test1()", "");
    if (handle < 0) return handle;
    const int code = getIdamErrorCode(handle);
    udaFree(handle);
    return code;
}

} // namespace

TEST_CASE("A server set while another thread goes back to its connection is kept", "[server_race]")
{
#ifdef SSLAUTHENTICATION
    const bool tls = GENERATE(false, true);
#else
    const bool tls = false;
#endif
    const bool at_once = GENERATE(false, true);    // false: the server is set after the other thread's request
    const std::string host = tls ? "SSL://127.0.0.1" : "127.0.0.1";
    const std::string expected = tls ? "nothing without TLS" : "no TLS";
    CAPTURE(host, at_once);

    closeAllConnections();
    PlainServer first;
    Recorder second;
    held = false;
    server_set = false;
    setGetStartHook(hold_at_stage);
    putIdamServer("127.0.0.1", first.port);
    REQUIRE(request() == 0);

    std::atomic<int> other_thread{-1};
    std::thread other([&] {
        putIdamServer("127.0.0.1", first.port);    // the next request looks for the open connection
        hold = at_once;
        other_thread = request();
        hold = false;
    });
    if (at_once) {
        wait_for([] { return held.load(); }, std::chrono::seconds(30));
        CHECK(held);
    } else {
        other.join();
    }
    putIdamServer(host.c_str(), second.port);
    server_set = true;
    if (other.joinable()) other.join();
    CHECK(other_thread == 0);

    const int code = request();    // the second server closes the connection, so this request cannot succeed
    INFO("the request of this thread ended with " << code << ", and the client names server " << getIdamServerHost() << ":"
         << getIdamServerPort() << " (first " << first.port << ", second " << second.port << ")");
    CHECK(second.finish() == expected);
    CHECK(code != 0);
    setGetStartHook(nullptr);
    closeAllConnections();
}

#ifdef SSLAUTHENTICATION
TEST_CASE("A thread does not go back to its connection without TLS once TLS is asked for", "[server_race]")
{
    closeAllConnections();
    PlainServer first;
    Recorder second;
    putIdamServer("127.0.0.1", first.port);
    REQUIRE(request() == 0);
    putIdamServer("SSL://127.0.0.1", second.port);
    int other_thread = 0;
    std::thread([&] { other_thread = request(); }).join();    // makes the next request, to the server just set
    CHECK(other_thread != 0);
    CHECK(second.finish() == "nothing without TLS");
    CHECK(request() != 0);    // the first server would answer
    closeAllConnections();
}
#endif
