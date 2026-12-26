// Create an IPv4 or IPv6 Socket Connection to the UDA server with a randomised time delay between connection attempts
//
//----------------------------------------------------------------
#ifdef _WIN32
#  include <cctype>
#  include <winsock2.h> // must be included before connection.h to avoid macro redefinition in rpc/types.h
#  ifdef _MSC_VER
#    define strncasecmp _strnicmp
#  endif
#endif

#include "cancelInternal.h"
#include "connection.h"
#include "hostRequest.h"

#include <atomic>

#include <cstdlib>
#include <cerrno>
#include <authentication/sigpipeGuard.h>
#include <map>
#include <mutex>
#ifndef _WIN32
#  include <pthread.h>
#endif
#include <utility>
#include <vector>
#include <string>
#include <boost/algorithm/string.hpp>

#if defined(__GNUC__) && !defined(__MINGW32__)
#  ifndef _WIN32
#    include <sys/socket.h>
#    include <netinet/in.h>
#    include <arpa/inet.h>
#    include <netdb.h>
#    include <netinet/tcp.h>
#  endif
#  include <unistd.h>
#  include <strings.h>
#else
#  include <process.h>
#  include <ws2tcpip.h>
#  define strcasecmp _stricmp
#  define sleep(DELAY) Sleep((DWORD)((DELAY)*1E3))
#  define close(SOCK) closesocket(SOCK)
#  ifndef __MINGW32__
#    pragma comment(lib, "Ws2_32.lib")
#  endif

#  ifndef EAI_SYSTEM
#    define EAI_SYSTEM -11 /* System error returned in 'errno'. */
#  endif
#endif

#include <clientserver/errorLog.h>
#include <clientserver/manageSockets.h>
#include <clientserver/socketIO.h>
#include <clientserver/sessionCancel.h>
#include <client/udaClient.h>
#include <client/udaClientHostList.h>
#include <logging/logging.h>

#include "getEnvironment.h"

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
#  include <authentication/udaClientSSL.h>
#endif

#if defined(COMPILER_GCC) || defined(__clang__)
#  define ALLOW_UNUSED_TYPE __attribute__((__unused__))
#else
#  define ALLOW_UNUSED_TYPE
#endif

#define PORT_STRING    64

static int client_socket = -1;
static SOCKETLIST client_socketlist;   // List of open sockets
static uda::client::SessionCanceller canceller;
// True only while idamGetAPI/idamGetBatchAPI are fetching: cancelling outside a get (an idle
// session, a put) must not abort the session, because a put is not atomic on the server.
static std::atomic<bool> get_scope_active{false};

namespace {

// What the user asked for when a host was set. The environment has only the name to connect to: an SSL:// prefix is taken
// off it, and an alias is replaced by the name in the host list. This keeps the rest for every later connection to the
// host, until a host is set again.
struct HostRequest {
    std::string host;  // The name this belongs to. If the environment has another one, a host has been set since
    std::string alias; // In the host list, if that is how the host was given
    bool prefix = false;
    bool tls = false;  // By the prefix or by the host list
};

// The functions that set a host do not take the client's lock, so another thread can call them while a connection is
// opened. This lock keeps the host name in the environment and what was asked for with it together.
// It is held for copies and for reading the host list, never while waiting for the network.
std::mutex host_mutex;

std::mutex& host_lockable()
{
#ifndef _WIN32
    // A child of fork() must not find it locked by a thread that it does not have
    static std::once_flag once;
    std::call_once(once, [] {
        pthread_atfork([] { host_mutex.lock(); }, [] { host_mutex.unlock(); }, [] { host_mutex.unlock(); });
    });
#endif
    return host_mutex;
}

HostRequest host_request;  // For ENVIRONMENT::server_host
HostRequest host_request2; // For ENVIRONMENT::server_host2
unsigned long server_settings = 0; // Counts the times that a host or port has been set. Under the same lock
std::map<int, HostRequest> socket_requests; // By descriptor: what each connection was opened for

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
bool has_tls_prefix(const char* host)
{
    return strncasecmp(host, "SSL://", 6) == 0;
}
#endif

// Bring the request up to date with the name in the environment, from which a prefix is removed
void settle_request(HostRequest& request, char* host)
{
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    if (has_tls_prefix(host)) {
        memmove(host, host + 6, strlen(host + 6) + 1);
        request = HostRequest{host, "", true, true};
        return;
    }
#endif
    if (request.host != host) {
        request = HostRequest{};
        request.host = host;
    }
}

// The host list entry for the host, if there is one. One host can have several entries: the alias tells which was meant
const HostData* find_host(HostRequest& request, const char* host)
{
    const std::string alias = request.alias.empty() ? host : request.alias;
    const HostData* entry = udaClientFindHostByAlias(alias.c_str());
    if (entry != nullptr) {
        request.alias = alias;
    } else {
        entry = udaClientFindHostByName(host);
    }
    request.tls = request.tls || (entry != nullptr && entry->isSSL);
    return entry;
}

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
// Whether the next connection to the host in the environment is to use TLS because of its name. The caller has the host lock
bool asks_for_tls(const char* host)
{
    if (has_tls_prefix(host)) {
        return true;
    }
    if (host_request.host == host) {
        return host_request.tls;
    }
    const HostData* entry = udaClientFindHostByName(host); // just set. (An alias is never the name of an open connection)
    return entry != nullptr && entry->isSSL;
}

// Whether the connection was opened for the same kind of session, TLS or not, as is asked for now
bool same_session_kind(int socket, bool tls)
{
    const auto opened_for = socket_requests.find(socket);
    return (opened_for != socket_requests.end() && opened_for->second.tls) == tls;
}

// The current socket is closed, or about to be, by other means than the end of its TLS session. Its number may be in use
// for a file of the application by the time the TLS state is released: nothing more is written to it.
void silence_tls_session()
{
    if (SSL* session = getUdaClientSSL()) {
        SSL_set_quiet_shutdown(session, 1);
    }
}
#endif

// The server in the environment, copied all at once: another thread can set one at any time
struct RequestedServer {
    std::string host;
    int port;
    bool reconnect;
    bool tls;
    unsigned long setting; // As counted by server_settings
};

RequestedServer requested_server()
{
    const ENVIRONMENT* environment = getIdamClientEnvironment();
    const std::lock_guard<std::mutex> lock(host_lockable());
    bool tls = false;
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    tls = asks_for_tls(environment->server_host);
#endif
    return {environment->server_host, environment->server_port, environment->server_reconnect != 0, tls, server_settings};
}

} // namespace

void setHost(const char* host, const int* port)
{
    ENVIRONMENT* environment = getIdamClientEnvironment();
    const std::lock_guard<std::mutex> lock(host_lockable());
    const std::string name = host; // It may be the environment's own string, from getIdamServerHost()
    if (port != nullptr || host_request.prefix || name != environment->server_host) {
        environment->server_reconnect = 1;
    }
    strcpy(environment->server_host, name.c_str());
    if (port != nullptr) {
        environment->server_port = *port;
    }
    host_request = HostRequest{};
    ++server_settings;
}

void setPort(int port)
{
    ENVIRONMENT* environment = getIdamClientEnvironment();
    const std::lock_guard<std::mutex> lock(host_lockable());
    if (environment->server_port != port) {
        environment->server_reconnect = 1;
    }
    environment->server_port = port;
    ++server_settings;
}

bool mayReturnToConnection(int socket)
{
    if (!isOpenSocket(socket)) {
        return false;
    }
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    const RequestedServer server = requested_server();
    if (server.tls || !same_session_kind(socket, false)) {
        const SOCKETS& record = client_socketlist.sockets[getSocketRecordId(&client_socketlist, socket)];
        return record.port == server.port && strcasecmp(record.host, server.host.c_str()) == 0 &&
               same_session_kind(socket, server.tls);
    }
#endif
    return true;
}

int udaServerForNewProcess(char* host, size_t host_size, int* port)
{
    if (host == nullptr || port == nullptr) {
        return -1;
    }
    const ENVIRONMENT* environment = getIdamClientEnvironment();
    const std::lock_guard<std::mutex> lock(host_lockable());
    std::string name = environment->server_host; // As it was given, if it has been set since the last connection
    if (host_request.host == name) {
        name = host_request.alias.empty() ? host_request.host : host_request.alias;
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
        if (host_request.tls) {
            name = "SSL://" + name; // Also if the host list asked for it: the other process may not find that entry
        }
#endif
    }
    if (name.size() >= host_size) {
        return -1;
    }
    memcpy(host, name.c_str(), name.size() + 1);
    *port = environment->server_port;
    return 0;
}

int connectionOpen()
{
    return client_socket != -1;
}

int connectionCancelled()
{
    return canceller.cancelled() ? 1 : 0;
}

int cancelConnection()
{
#ifdef FATCLIENT
    return static_cast<int>(uda::client::CancelResult::Unsupported);
#else
    if (!get_scope_active.load()) {
        return static_cast<int>(uda::client::CancelResult::Nothing);
    }
    return static_cast<int>(canceller.cancel());
#endif
}

int cancelSentSinceGetStart()
{
    // Only while a get is in flight: a put, which has no scope, must not see the record of an earlier get
    return get_scope_active.load() && canceller.sent() ? 1 : 0;
}

void setGetScopeActive(int active)
{
    if (active != 0) {
        // Before the scope is marked active, so that a cancel which passes the guard cannot be forgotten
        canceller.begin_request();
    }
    get_scope_active.store(active != 0);
}

static std::atomic<GetStartHook> get_start_hook{nullptr};

void setGetStartHook(GetStartHook hook)
{
    get_start_hook.store(hook);
}

void runGetStartHook(int stage)
{
    GetStartHook hook = get_start_hook.load();
    if (hook != nullptr) {
        hook(stage);
    }
}

void forgetConnectionAfterFork()
{
    canceller.forget_after_fork();
    get_scope_active.store(false);
}

int isOpenSocket(int socket)
{
    if (socket < 0) {
        return 0;
    }
    int id = getSocketRecordId(&client_socketlist, socket);
    return id >= 0 && client_socketlist.sockets[id].status == 1;
}

int reconnect(ENVIRONMENT* environment, XDR** client_input, XDR** client_output, time_t* tv_server_start,
              int* user_timeout)
{
    int err = 0;

    // Save current client and server timer settings, Socket and XDR handles

    time_t tv_server_start0 = *tv_server_start;
    int user_timeout0 = *user_timeout;
    int clientSocket0 = client_socket;
    XDR* clientInput0 = *client_input;
    XDR* clientOutput0 = *client_output;
	int proto_version=environment->protocol_version;
	int server_version=environment->server_version;

    // Identify the current Socket connection in the Socket List

    int socketId = client_socket >= 0 ? getSocketRecordId(&client_socketlist, client_socket) : -1;

    const RequestedServer server = requested_server();

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    // A TLS connection cannot be parked and resumed. The TLS state (the SSL object) and the XDR streams are
    // process-wide, not per socket, and opening the next connection replaces them, so restoring the descriptor alone
    // would send the request through the wrong connection's TLS session to the wrong server. Leave the current
    // connection properly (close_notify, then close the socket) before moving to a different endpoint; the code below
    // then opens a fresh connection with its own handshake.
    if (server.reconnect && socketId >= 0 && client_socket >= 0 && !getUdaClientSSLDisabled()) {
        const SOCKETS& current = client_socketlist.sockets[socketId];
        if (current.port != server.port || server.host != current.host || !same_session_kind(client_socket, server.tls)) {
            UDA_LOG(UDA_LOG_DEBUG, "TLS endpoint changed: closing the connection to %s:%d\n", current.host, current.port);
            if (*client_input != nullptr && (*client_input)->x_ops != nullptr) {
                xdr_destroy(*client_input);
                (*client_input)->x_ops = nullptr;
            }
            if (*client_output != nullptr && (*client_output)->x_ops != nullptr) {
                xdr_destroy(*client_output);
                (*client_output)->x_ops = nullptr;
            }
            closeUdaClientSSL();                          // close_notify first, while the socket is still open
            closeConnection(ClosedownType::CLOSE_SOCKETS);
            socketId = -1;                                // nothing left to save back into the list
        }
    }
#endif

    // Instance a new server if the Client has changed the host and/or port number

    if (server.reconnect) {
        // Only an open connection to the endpoint can be reused: closed records are skipped
        int openId = findOpenSocketRecordId(&client_socketlist, TYPE_UDA_SERVER, server.host.c_str(), server.port);
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
        if (openId >= 0 && !same_session_kind(client_socketlist.sockets[openId].fh, server.tls)) {
            openId = -1; // Above all, no plain connection when TLS is asked for
        }
#endif
        if (openId >= 0) {
            environment->server_socket = client_socketlist.sockets[openId].fh;
            environment->server_change_socket = 1;
        } else {
            time(tv_server_start);                     // Start a New Server AGE timer
            client_socket = -1;                          // Flags no Socket is open
            environment->server_change_socket = 0;      // Client doesn't know the Socket ID so disable
			environment->protocol_version=-1;
			environment->server_version = 0;
        }
    }

    // Client manages connections through the Socket id and specifies which running server to connect to

    if (environment->server_change_socket) {
        if (!isOpenSocket(environment->server_socket)) {
            err = NO_SOCKET_CONNECTION;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "The User Specified Socket Connection does not exist");
            // Forget the bad request, so it cannot fail every later call
            environment->server_change_socket = 0;
            environment->server_socket = client_socket;
            return err;
        }

        // replace with previous timer settings and XDR handles

        int newsocketId = getSocketRecordId(&client_socketlist, environment->server_socket);

        *tv_server_start = client_socketlist.sockets[newsocketId].tv_server_start;
        *user_timeout = client_socketlist.sockets[newsocketId].user_timeout;
        client_socket = client_socketlist.sockets[newsocketId].fh;
        *client_input = client_socketlist.sockets[newsocketId].Input;
        *client_output = client_socketlist.sockets[newsocketId].Output;
        canceller.publish(client_socket);

        environment->server_change_socket = 0;
        environment->server_socket = client_socketlist.sockets[newsocketId].fh;
        runGetStartHook(3);
        const std::lock_guard<std::mutex> lock(host_lockable());
        if (server_settings == server.setting) {
            environment->server_reconnect = 0;
            environment->server_port = client_socketlist.sockets[newsocketId].port;
            strcpy(environment->server_host, client_socketlist.sockets[newsocketId].host);
            const auto opened_for = socket_requests.find(client_socket);
            host_request = opened_for != socket_requests.end() ? opened_for->second : HostRequest{};
        } else {
            environment->server_reconnect = 1; // Another thread has set a server meanwhile: that is for the next request
        }
		environment->protocol_version = client_socketlist.sockets[newsocketId].protocol_version;
		environment->server_version = client_socketlist.sockets[newsocketId].server_version;
    }

    // save Previous data if a previous socket existed

    if (socketId >= 0) {
        client_socketlist.sockets[socketId].tv_server_start = tv_server_start0;
        client_socketlist.sockets[socketId].user_timeout = user_timeout0;
        client_socketlist.sockets[socketId].fh = clientSocket0;
        client_socketlist.sockets[socketId].Input = clientInput0;
        client_socketlist.sockets[socketId].Output = clientOutput0;
		client_socketlist.sockets[socketId].protocol_version=proto_version;
		client_socketlist.sockets[socketId].server_version=server_version;
    }

    return err;
}

void localhostInfo(int* ai_family)
{
    char addr_buf[64];
    struct addrinfo* info = nullptr, * result = nullptr;
    getaddrinfo("localhost", nullptr, nullptr, &info);
    result = info;    // Take the first linked list member
    if (result->ai_family == AF_INET) {
        *ai_family = AF_INET;
        inet_ntop(AF_INET, &((struct sockaddr_in*)result->ai_addr)->sin_addr, addr_buf, sizeof(addr_buf));
        UDA_LOG(UDA_LOG_DEBUG, "localhost Information: IPv4 - %s\n", addr_buf);
    } else {
        *ai_family = AF_INET6;
        inet_ntop(AF_INET6, &((struct sockaddr_in6*)result->ai_addr)->sin6_addr, addr_buf, sizeof(addr_buf));
        UDA_LOG(UDA_LOG_DEBUG, "localhost Information: IPv6 - %s\n", addr_buf);
    }
    if (info) freeaddrinfo(info);
}

void setHints(struct addrinfo* hints, const char* hostname)
{
    hints->ai_family = AF_UNSPEC;
    hints->ai_socktype = SOCK_STREAM;
    hints->ai_flags = 0; //AI_CANONNAME | AI_V4MAPPED | AI_ALL | AI_ADDRCONFIG ;
    hints->ai_protocol = 0;
    hints->ai_canonname = nullptr;
    hints->ai_addr = nullptr;
    hints->ai_next = nullptr;

    // RC Fix IPv6 connection for localhost
    hints->ai_family = AF_INET;
    return;

    // Localhost? Which IP family? (AF_UNSPEC gives an 'Unknown Error'!)

    if (!strcmp(hostname, "localhost")) localhostInfo(&hints->ai_family);

    // Is the address Numeric? Is it IPv6?

    if (strchr(hostname, ':')) {        // Appended port number should have been stripped off
        hints->ai_family = AF_INET6;
        hints->ai_flags = hints->ai_flags | AI_NUMERICHOST;
    } else {
        // make a list of address components
        std::vector<std::string> list;
        boost::split(list, hostname, boost::is_any_of("."), boost::token_compress_on);

        // Are all address components numeric?
        bool isNumeric = true;
        for (const auto& token : list) {
            size_t lstr = token.size();
            for (size_t j = 0; j < lstr; j++) {
                isNumeric &= (bool)std::isdigit(token[j]);
            }
        }

        if (isNumeric) {
            hints->ai_flags = hints->ai_flags | AI_NUMERICHOST;
        }
    }
}

int createConnection(XDR* client_input, XDR* client_output, time_t *tv_server_start, int user_timeout, int client_version)
{
    int rc;

    static int max_socket_delay = -1;
    static int max_socket_attempts = -1;

    if (max_socket_delay < 0) {
        char* env = getenv("UDA_MAX_SOCKET_DELAY");
        if (env == nullptr) {
            max_socket_delay = 10;
        } else {
            max_socket_delay = (int)strtol(env, nullptr, 10);
        }
    }

    if (max_socket_attempts < 0) {
        char* env = getenv("UDA_MAX_SOCKET_ATTEMPTS");
        if (env == nullptr) {
            max_socket_attempts = 3;
        } else {
            max_socket_attempts = (int)strtol(env, nullptr, 10);
        }
    }

    ENVIRONMENT* environment = getIdamClientEnvironment();

    if (client_socket >= 0) {
        // Check Already Opened?
        return 0;
    }

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    // A connection closed by closeAllConnections() leaves its TLS state behind, which would be taken for that of the new
    // one
    silence_tls_session();
    closeUdaClientSSL();
    putUdaClientSSLSocket(client_socket);
#endif

#ifdef _WIN32                            // Initialise WINSOCK Once only
    static unsigned int    initWinsock = 0;
    WORD sockVersion;
    WSADATA wsaData;
    if (!initWinsock) {
        sockVersion = MAKEWORD(2, 2);                // Select Winsock version 2.2
        WSAStartup(sockVersion, &wsaData);
        initWinsock = 1;
    }
#endif

    // Identify the UDA server host and is the socket IPv4 or IPv6?

    // The name, port and request of this connection. Those in the environment can be set again while it is opened: that is
    // then for the next one, for which server_reconnect stays set
    std::unique_lock<std::mutex> host_lock(host_lockable());
    environment->server_reconnect = 0;
    settle_request(host_request, environment->server_host);
    std::string connect_host = environment->server_host;
    const char* hostname = connect_host.c_str();
    char serviceport[PORT_STRING];

    // Check if the host_name is an alias for an IP address or domain name in the client configuration - replace if found

    const HostData* host = find_host(host_request, hostname);
    if (host != nullptr) {
        // By alias, or the domain name or ip address is listed
        if (host->host_name.empty()) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, -1,
                         "The host_name is not recognised for the host alias provided!");
            return -1;
        }
        if (strcasecmp(environment->server_host, host->host_name.c_str()) != 0) {
            strcpy(environment->server_host, host->host_name.c_str());    // Replace
        }
        host_request.host = environment->server_host;
        connect_host = environment->server_host;
        hostname = connect_host.c_str();
        int port = host->port;
        if (port > 0 && environment->server_port != port) {
            environment->server_port = port;
        }
    }
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    putClientHost(host);
#endif
    int connect_port = environment->server_port;
    HostRequest opened_for = host_request;
    host_lock.unlock();
    snprintf(serviceport, PORT_STRING, "%d", connect_port);

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    putUdaClientSSLProtocol(opened_for.tls ? 1 : 0);
#endif

    // Resolve the Host and the IP protocol to be used (Hints not used)

    struct addrinfo* result = nullptr;
    struct addrinfo hints = { 0 };
    setHints(&hints, hostname);

    errno = 0;
    // RC if ((rc = getaddrinfo(hostname, serviceport, &hints, &result)) != 0 || (errno != 0 && errno != ESRCH)) {
    if ((rc = getaddrinfo(hostname, serviceport, &hints, &result)) != 0) {
        addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, rc, (char*)gai_strerror(rc));
        if (rc == EAI_SYSTEM || errno != 0) addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, errno, "");
        if (result) freeaddrinfo(result);
        return -1;
    }

    if (result->ai_family == AF_INET) {
        UDA_LOG(UDA_LOG_DEBUG, "Socket Connection is IPv4\n");
    } else {
        UDA_LOG(UDA_LOG_DEBUG, "Socket Connection is IPv6\n");
    }

    errno = 0;
    client_socket = socket(result->ai_family, result->ai_socktype, result->ai_protocol);

    if (client_socket < 0 || errno != 0) {
        if (errno != 0) {
            addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, errno, "");
        } else {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, -1, "Problem Opening Socket");
        }
        if (client_socket != -1)
#ifndef _WIN32
        {
            close(client_socket);
        }
#else
        closesocket(client_socket);
#endif
        client_socket = -1;
        freeaddrinfo(result);
        return -1;
    }

    // Connect to server

    errno = 0;
    while ((rc = connect(client_socket, result->ai_addr, result->ai_addrlen)) && errno == EINTR) {}

    if (rc < 0 || (errno != 0 && errno != EINTR)) {

        // Try again for a maximum number of tries with a random time delay between attempts

        int ps;
        ps = getpid();
        srand((unsigned int)ps);                                                // Seed the random number generator with the process id
        unsigned int delay = max_socket_delay > 0 ? (unsigned int)(rand() % max_socket_delay) : 0; // random delay
        sleep(delay);
        for (int i = 0; i < max_socket_attempts; i++) {                             // try again
            while ((rc = connect(client_socket, result->ai_addr, result->ai_addrlen)) && errno == EINTR) {}

            if (rc == 0) break;    // Not errno: it keeps the error of an earlier attempt

            delay = max_socket_delay > 0 ? (unsigned int)(rand() % max_socket_delay) : 0;
            sleep(delay);                            // wait period
        }

        if (rc != 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Connect errno = %d\n", errno);
            UDA_LOG(UDA_LOG_DEBUG, "Connect rc = %d\n", rc);
            UDA_LOG(UDA_LOG_DEBUG, "Unable to connect to primary host: %s on port %s\n", hostname, serviceport);
        }

        // Abandon the principal Host - attempt to connect to the secondary host
        if (rc < 0 && strcmp(connect_host.c_str(), environment->server_host2) != 0 &&
            strlen(environment->server_host2) > 0) {

            freeaddrinfo(result);
            result = nullptr;
#ifndef _WIN32
            close(client_socket);
#else
            closesocket(client_socket);
#endif
            client_socket = -1;
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
            putClientHost(nullptr);
#endif
            host_lock.lock();
            settle_request(host_request2, environment->server_host2);
            connect_host = environment->server_host2;
            hostname = connect_host.c_str();

            // Check if the host_name is an alias for an IP address or name in the client configuration - replace if found

            host = find_host(host_request2, hostname);
            if (host != nullptr) {
                if (host->host_name.empty()) {
                    addIdamError(UDA_CODE_ERROR_TYPE, __func__, -1,
                                 "The hostname2 is not recognised for the host alias provided!");
                    return -1;
                }
                if (strcasecmp(environment->server_host2, host->host_name.c_str()) != 0) {
                    strcpy(environment->server_host2, host->host_name.c_str());
                }
                host_request2.host = environment->server_host2;
                connect_host = environment->server_host2;
                hostname = connect_host.c_str();
                int port = host->port;
                if (port > 0 && environment->server_port2 != port) {
                    environment->server_port2 = port;
                }
            }
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
            putClientHost(host);
#endif
            connect_port = environment->server_port2;
            opened_for = host_request2;
            host_lock.unlock();
            snprintf(serviceport, PORT_STRING, "%d", connect_port);

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
            putUdaClientSSLProtocol(opened_for.tls ? 1 : 0);
#endif

            // Resolve the Host and the IP protocol to be used (Hints not used)

            setHints(&hints, hostname);

            errno = 0;
            // Not errno: a successful call can leave it set, as glibc 2.28 does for the first name that it looks up
            if ((rc = getaddrinfo(hostname, serviceport, &hints, &result)) != 0) {
                addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, rc, (char*)gai_strerror(rc));
                if (rc == EAI_SYSTEM || errno != 0) addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, errno, "");
                if (result) freeaddrinfo(result);
                return -1;
            }
            errno = 0;
            client_socket = socket(result->ai_family, result->ai_socktype, result->ai_protocol);

            if (client_socket < 0 || errno != 0) {
                if (errno != 0) {
                    addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, errno, "");
                } else {
                    addIdamError(UDA_CODE_ERROR_TYPE, __func__, -1, "Problem Opening Socket");
                }
                if (client_socket != -1)
#ifndef _WIN32
                {
                    close(client_socket);
                }
#else
                closesocket(client_socket);
#endif
                client_socket = -1;
                freeaddrinfo(result);
                return -1;
            }

            for (int i = 0; i < max_socket_attempts; i++) {
                while ((rc = connect(client_socket, result->ai_addr, result->ai_addrlen)) && errno == EINTR) {}
                if (rc == 0) {
                    const std::lock_guard<std::mutex> lock(host_lockable());
                    if (!environment->server_reconnect) {    // Not if a server has been set meanwhile: that is the next one
                        int port = environment->server_port2;                // Swap data so that accessor function reports correctly
                        environment->server_port2 = environment->server_port;
                        environment->server_port = port;
                        std::string name = environment->server_host2;
                        strcpy(environment->server_host2, environment->server_host);
                        strcpy(environment->server_host, name.c_str());
                        std::swap(host_request, host_request2);
                    }
                    break;
                }
                delay = max_socket_delay > 0 ? (unsigned int)(rand() % max_socket_delay) : 0;
                sleep(delay);                            // wait period
            }
        }

        if (rc < 0) {
            if (errno != 0) {
                addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, errno, "");
            } else {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, -1, "Unable to Connect to Server Stream Socket");
            }
            if (client_socket != -1)
#ifndef _WIN32
            {
                close(client_socket);
            }
#else
            closesocket(client_socket);
#endif
            client_socket = -1;
            if (result) freeaddrinfo(result);
            return -1;
        }
        errno = 0;    // A success leaves the error of an earlier attempt, which a later failure would be logged with
    }

    if (result) freeaddrinfo(result);

    // Leave TCP buffer sizing to the operating system so it can autotune.

    int on = 1;
    if (setsockopt(client_socket, SOL_SOCKET, SO_KEEPALIVE, (char*)&on, sizeof(on)) < 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, -1, "Error Setting KEEPALIVE on Socket");
        close(client_socket);
        client_socket = -1;
        return -1;
    }
    on = 1;
    if (setsockopt(client_socket, IPPROTO_TCP, TCP_NODELAY, (char*)&on, sizeof(on)) < 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, -1, "Error Setting NODELAY on Socket");
        close(client_socket);
        client_socket = -1;
        return -1;
    }

    // Add New Socket to the Socket's List
    int socketId = -1;
    if (addSocket(&client_socketlist, TYPE_UDA_SERVER, 1, &connect_host[0], connect_port, client_socket) != 0
        || (socketId = getSocketRecordId(&client_socketlist, client_socket)) < 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, -1, "Unable to register the Socket Connection");
        close(client_socket);
        client_socket = -1;
        return -1;
    }
    socket_requests[client_socket] = opened_for;
    SOCKETS* socket_record = &client_socketlist.sockets[socketId];
    socket_record->Input = client_input;
    socket_record->Output = client_output;
    socket_record->user_timeout = user_timeout;
    socket_record->tv_server_start = *tv_server_start;
    socket_record->protocol_version = client_version;
    socket_record->server_version = 0;
    environment->server_change_socket = 0;
    environment->server_socket = client_socket;
	environment->protocol_version=client_version;
	environment->server_version=0;

    // Write the socket number and resolved hostname to the SSL functions.
    // putClientHostname() must be called with the final connected hostname so that
    // TLS hostname verification works even when no host-list entry exists (g_host == nullptr).

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    putClientHostname(connect_host.c_str());
    putUdaClientSSLSocket(client_socket);
#endif

    canceller.publish(client_socket);

    return 0;
}

void closeOtherConnections()
{
    // Close every open connection but the current one: they share the XDR streams, and over TLS the SSL object, that
    // the current connection has just replaced.
    for (int i = 0; i < client_socketlist.nsocks; i++) {
        const int fh = client_socketlist.sockets[i].fh;
        if (client_socketlist.sockets[i].status == 1 && fh >= 0 && fh != client_socket) {
            closeClientSocket(&client_socketlist, fh);
        }
    }
}

void closeAllConnections()
{
    closeConnection(ClosedownType::CLOSE_ALL);
}

void closeConnection(ClosedownType type)
{
    // Stop cancelConnection() using a descriptor before it can be closed and reused.
    canceller.retract();
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    silence_tls_session();
#endif
    // The environment must not keep naming a socket that is closed. A pending switch to another open
    // connection (server_socket differs from the one being closed) is left alone.
    ENVIRONMENT* environment = getIdamClientEnvironment();
    const bool forget_environment_socket = type == ClosedownType::CLOSE_ALL || environment->server_socket == client_socket;
    if (client_socket >= 0 && type != ClosedownType::CLOSE_ALL) {
        closeClientSocket(&client_socketlist, client_socket);
    } else {
        closeClientSockets(&client_socketlist);
    }

    client_socket = -1;
    if (forget_environment_socket) {
        environment->server_socket = -1;
    }
    canceller.reset();
}

int clientWriteout(void* iohandle ALLOW_UNUSED_TYPE, char* buf, int count)
{
    // A write to a peer that has gone returns EPIPE rather than raising SIGPIPE, which would end the application with
    // status 141. The guard keeps the signal from being delivered for this write only (see sigpipeGuard.h): the
    // application's SIGPIPE handling is never changed, and other threads are unaffected.
    int rc = 0;
    int write_errno = 0;
    {
        uda::authentication::SigpipeGuard sigpipe_guard;

        // Write all of it (continuing after a short write, and when interrupted as happens if called from IDL)

        errno = 0;
        rc = udaWriteAll(client_socket, buf, count);
        write_errno = errno;
    }

    if (rc < 0) {
        switch (write_errno) {
            case ECONNRESET:
            case EPIPE:
                UDA_LOG(UDA_LOG_DEBUG, "ECONNRESET error!\n");
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, -2,
                             "ECONNRESET: The server program has crashed or closed the socket unexpectedly");
                return -2;
            case ENETUNREACH:
                UDA_LOG(UDA_LOG_DEBUG, "ENETUNREACH error!\n");
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, -3, "Server Unavailable: ENETUNREACH");
                return -3;
            case ECONNREFUSED:
                UDA_LOG(UDA_LOG_DEBUG, "ECONNREFUSED error!\n");
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, -4, "Server Unavailable: ECONNREFUSED");
                return -4;
            default:
                addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, write_errno, "");
                return -1;
        }
    }

    return rc;
}

int clientReadin(void* iohandle ALLOW_UNUSED_TYPE, char* buf, int count)
{
    int rc;

    errno = 0;

    // The socket is blocking: read() waits until the server answers or hangs up, with no polling

    // Read from it, checking for EINTR, as happens if called from IDL

#ifndef _WIN32
    while (((rc = (int)read(client_socket, buf, count)) == -1) && (errno == EINTR)) {}
#else
    while (((rc = recv(client_socket, buf, count, 0)) == SOCKET_ERROR) && (errno == EINTR)) {}
#endif

    // As we have waited to be told that there is data to be read, if nothing
    // arrives, then there must be an error

    if (!rc) {
        rc = -1;
        if (errno != 0 && errno != EINTR) {
            addIdamError(UDA_SYSTEM_ERROR_TYPE, __func__, rc, "");
        }
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, rc, "No Data waiting at Socket when Data Expected!");
    }

    return rc;
}
