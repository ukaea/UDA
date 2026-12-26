// One thread sets a server during the request of another to a different server: the next request goes to the server that was
// set, and with TLS if that was asked for. The requesting thread is held until the other has set its server: by
// setGetStartHook() between its choice of an open connection and the change of the environment, or in this program's connect().
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <client/accAPI.h>
#include <client/cancelInternal.h>
#include <client/connection.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>
#include <clientserver/errorLog.h>

#include <arpa/inet.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace {

thread_local bool hold = false;            // at the next request that goes back to an open connection
thread_local bool hold_connect = false;    // at the next connection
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

void hold_if(bool& wanted)
{
    if (wanted) {
        wanted = false;
        held = true;
        wait_for([] { return server_set.load(); }, std::chrono::seconds(30));
    }
}

// Called by the client for each request, on the thread that makes it
void hold_at_stage(int stage)
{
    if (stage == 3) hold_if(hold);
}

// Sets a server while the other thread, which has begun a request, is held
void set_server_when_held(const char* host, int port)
{
    wait_for([] { return held.load(); }, std::chrono::seconds(30));
    CHECK(held);
    putIdamServer(host, port);
    server_set = true;
}

void start_test()
{
    setenv("UDA_MAX_SOCKET_ATTEMPTS", "1", 1);
    setenv("UDA_MAX_SOCKET_DELAY", "0", 1);
    closeAllConnections();
    held = false;
    server_set = false;
    setGetStartHook(hold_at_stage);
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

class Directory
{
  public:
    Directory()
    {
        std::string name = (std::filesystem::temp_directory_path() / "uda_server_race_XXXXXX").string();
        REQUIRE(mkdtemp(&name[0]) != nullptr);
        path = name;
    }
    Directory(const Directory&) = delete;
    Directory& operator=(const Directory&) = delete;
    ~Directory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    std::filesystem::path path;
};

// A real server, with one process for each connection. With TLS if it is given the directory of the certificates
class Server
{
  public:
    explicit Server(const Directory* certificates = nullptr)
    {
        const std::string server = required("TEST_SERVER");
        const std::filesystem::path plugin = required("TEST_PLUGIN");
        const auto registry = directory_.path / "plugins.conf";
        std::ofstream(registry) << "TESTPLUGIN, function, testplugin, " << plugin.filename().string()
                                << ", *, 2, 1, 1, test, TESTPLUGIN::test1()\n";
        const int listener = listen_on_free_port(port);
        pid_ = fork();
        REQUIRE(pid_ >= 0);
        if (pid_ == 0) {
            setpgid(0, 0);
            alarm(60);
            signal(SIGCHLD, SIG_IGN);
            int fd = -1;
            do {
                if (fd >= 0) close(fd);
                fd = accept(listener, nullptr, nullptr);
                if (fd < 0) _exit(1);
            } while (fork() != 0);
            signal(SIGCHLD, SIG_DFL);
            alarm(60);
            dup2(fd, 0);
            dup2(fd, 1);
            dup2(open("/dev/null", O_WRONLY), 2);
            setenv("UDA_LOG", directory_.path.c_str(), 1);
            setenv("UDA_PLUGIN_CONFIG", registry.c_str(), 1);
            setenv("UDA_PLUGIN_DIR", plugin.parent_path().c_str(), 1);
            setenv("UDA_LANDLOCK", "off", 1);    // not a confinement test
            if (certificates == nullptr) {
                setenv("UDA_SERVER_SSL_AUTHENTICATE", "OFF", 1);
            } else {
                setenv("UDA_SERVER_TLS_MODE", "mutual", 1);
                setenv("UDA_SERVER_TLS_CERT", (certificates->path / "test.pem").c_str(), 1);
                setenv("UDA_SERVER_TLS_KEY", (certificates->path / "test.key").c_str(), 1);
                setenv("UDA_SERVER_TLS_CA_CERT", (certificates->path / "ca.pem").c_str(), 1);
            }
            execl(server.c_str(), server.c_str(), static_cast<char*>(nullptr));
            _exit(1);
        }
        setpgid(pid_, pid_);
        close(listener);
    }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    ~Server()
    {
        kill(-pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
    }
    int port = 0;

  private:
    Directory directory_;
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

extern "C" int connect(int fd, const struct sockaddr* address, socklen_t length)
{
    const int error = errno;    // the client reads it, and the real one leaves it alone when it succeeds
    hold_if(hold_connect);
    errno = error;
    static const auto real = reinterpret_cast<int (*)(int, const struct sockaddr*, socklen_t)>(dlsym(RTLD_NEXT, "connect"));
    return real(fd, address, length);
}

TEST_CASE("A server set during the request of another thread is kept", "[server_race]")
{
#ifdef SSLAUTHENTICATION
    const bool tls = GENERATE(false, true);
#else
    const bool tls = false;
#endif
    const std::string host = tls ? "SSL://127.0.0.1" : "127.0.0.1";
    const std::string expected = tls ? "nothing without TLS" : "no TLS";
    const std::string other_request =
        GENERATE("sets the server of its open connection", "goes back to its open connection", "opens a connection");
    const bool during = GENERATE(false, true);    // false: the server is set after the other thread's request
    CAPTURE(host, other_request, during);

    start_test();
    Server first;
    Server own;    // of this thread
    Recorder next;
    std::atomic<int> requests{0};
    std::atomic<bool> go_on{false};
    std::atomic<int> code_of_other{-1};
    std::thread other([&] {
        putIdamServer("127.0.0.1", first.port);
        if (other_request != "opens a connection") code_of_other = request();
        requests = 1;
        wait_for([&] { return go_on.load(); }, std::chrono::seconds(30));
        if (other_request != "goes back to its open connection") putIdamServer("127.0.0.1", first.port);
        (other_request == "opens a connection" ? hold_connect : hold) = during;
        code_of_other = request();
        hold = hold_connect = false;
        requests = 2;
    });
    wait_for([&] { return requests == 1; }, std::chrono::seconds(30));
    putIdamServer("127.0.0.1", own.port);
    const int code_of_own = request();
    go_on = true;
    if (!during) {
        wait_for([&] { return requests == 2; }, std::chrono::seconds(30));
        held = true;
    }
    set_server_when_held(host.c_str(), next.port);
    other.join();
    CHECK(code_of_own == 0);
    CHECK(code_of_other == 0);
    CHECK(getIdamServerPort() == next.port);

    const int code = request();    // the server that was set closes the connection, so this request cannot succeed
    CHECK(next.finish() == expected);
    CHECK(code != 0);
    closeAllConnections();
}

TEST_CASE("A setting that changes nothing leaves each thread with its own server", "[server_race]")
{
    const bool host = GENERATE(false, true);
    CAPTURE(host);
    start_test();
    Server first;
    Server own;    // of this thread
    std::atomic<int> requests{0};
    std::atomic<bool> go_on{false};
    int ports[2] = {};
    int codes[3] = {-1, -1, -1};
    std::thread other([&] {
        putIdamServer("127.0.0.1", first.port);
        codes[0] = request();
        requests = 1;
        wait_for([&] { return go_on.load(); }, std::chrono::seconds(30));
        hold = true;
        for (int i = 0; i < 2; ++i) {
            codes[i + 1] = request();
            ports[i] = getIdamServerPort();
        }
        hold = false;
    });
    wait_for([&] { return requests == 1; }, std::chrono::seconds(30));
    putIdamServer("127.0.0.1", own.port);
    const int code_of_own = request();
    go_on = true;
    wait_for([] { return held.load(); }, std::chrono::seconds(30));
    CHECK(held);
    host ? putIdamServerHost("127.0.0.1") : putIdamServerPort(own.port);
    server_set = true;
    other.join();
    CHECK(code_of_own == 0);
    for (const int code : codes) CHECK(code == 0);
    for (const int port : ports) CHECK(port == first.port);
    CHECK(request() == 0);
    CHECK(getIdamServerPort() == own.port);
    closeAllConnections();
}

#ifdef SSLAUTHENTICATION
TEST_CASE("A thread does not go back to its connection without TLS once TLS is asked for", "[server_race]")
{
    start_test();
    Server first;
    Recorder second;
    putIdamServer("127.0.0.1", first.port);
    REQUIRE(request() == 0);
    putIdamServer("SSL://127.0.0.1", second.port);
    int code_of_other = 0;
    std::thread([&] { code_of_other = request(); }).join();    // makes the next request, to the server just set
    CHECK(code_of_other != 0);
    CHECK(second.finish() == "nothing without TLS");
    CHECK(request() != 0);    // the first server would answer
    closeAllConnections();
}

TEST_CASE("A server set while another thread goes on with its TLS connection leaves TLS in order", "[server_race]")
{
    start_test();
    Directory certificates;
    std::ofstream(certificates.path / "san.cnf") << "subjectAltName=IP:127.0.0.1\n";
    const std::string commands = "cd '" + certificates.path.string() + "' && { openssl req -x509 -newkey rsa:2048 -nodes "
        "-keyout ca.key -out ca.pem -days 2 -subj /CN=uda-test-ca && openssl req -newkey rsa:2048 -nodes -keyout test.key "
        "-out test.csr -subj /CN=test && openssl x509 -req -in test.csr -CA ca.pem -CAkey ca.key -CAcreateserial "
        "-out test.pem -days 2 -extfile san.cnf; } >/dev/null 2>&1";
    if (std::system("command -v openssl >/dev/null") != 0) SKIP("needs the openssl command");
    REQUIRE(std::system(commands.c_str()) == 0);
    std::ofstream(certificates.path / "hosts.cfg") << "hostName SSL://127.0.0.1\n";    // TLS by the host list
    setenv("UDA_CLIENT_HOSTS_CONFIG", (certificates.path / "hosts.cfg").c_str(), 1);
    setenv("UDA_CLIENT_TLS_CERT", (certificates.path / "test.pem").c_str(), 1);
    setenv("UDA_CLIENT_TLS_KEY", (certificates.path / "test.key").c_str(), 1);
    setenv("UDA_CLIENT_TLS_CA_CERT", (certificates.path / "ca.pem").c_str(), 1);

    Server secure(&certificates);
    Server plain;
    std::atomic<int> code_of_other{-1};
    putIdamServer("127.0.0.1", secure.port);
    CHECK(request() == 0);
    std::thread other([&] {
        putIdamServer("127.0.0.1", secure.port);    // the same again: its connection is kept
        hold = true;
        code_of_other = request();
        hold = false;
    });
    set_server_when_held("localhost", plain.port);
    other.join();
    CHECK(code_of_other == 0);
    CHECK(getIdamServerPort() == plain.port);
    CHECK(request() == 0);
    putIdamServer("127.0.0.1", secure.port);
    CHECK(request() == 0);    // over a new TLS connection: the server refuses any other

    closeAllConnections();
    for (const char* name : {"UDA_CLIENT_HOSTS_CONFIG", "UDA_CLIENT_TLS_CERT", "UDA_CLIENT_TLS_KEY", "UDA_CLIENT_TLS_CA_CERT"}) unsetenv(name);
}
#endif
