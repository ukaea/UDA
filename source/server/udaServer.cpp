#include <clientserver/socketIO.h>
#include <common/uda_env_options.hpp>
#include <fmt/format.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__GNUC__)
#include <strings.h>
#else
#define strncasecmp _strnicmp
#endif

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>
#include <unistd.h>

#include <authentication/auth_error.h>
#include <authentication/auth_log.h>
#include <authentication/claims.h>
#include <cache/memcache.hpp>
#include <clientserver/compressDimInternal.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/manageSockets.h>
#include <clientserver/nativeLong.h>
#include <clientserver/printStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/udaErrors.h>
#include <clientserver/xdrlib.h>
#include <common/uuid.hpp>
#include <logging/accessLog.h>
#include <server/serverPlugin.h>
#include <structures/struct.h>

#include "structureTypeIndex.h"
#include "auth_block_scrub.h"
#include "closeServerSockets.h"
#include "createXDRStream.h"
#include "getServerEnvironment.h"
#ifdef OIDCAUTHENTICATION
#include "handshake_auth.h"
#endif
#include "handshake_deadline.h"
#include "initPluginList.h"
#include "landlock.h"
#include "pluginStreamRedirect.hpp"
#include "serverAdopt.h"
#include "serverGetData.h"
#include "serverLegacyPlugin.h"
#include "serverProcessing.h"
#include "serverStartup.h"
#include "udaLegacyServer.h"
#include "writer.h"

#ifdef SECURITYENABLED
#include <security/serverAuthentication.h>
#endif

// The SECURITYENABLED path replaces handshakeClient() with authenticateClient(), which
// never runs the bearer-token gate: with OIDC also enabled, UDA_SERVER_AUTHENTICATION=OIDC
// would serve every client unchecked. Refuse the combination at build time.
#if defined(SECURITYENABLED) && defined(OIDCAUTHENTICATION)
#error                                                                                                                 \
    "SECURITYENABLED bypasses the OIDC bearer-token handshake; build with ENABLE_OIDC_AUTH=OFF or without SECURITYENABLED"
#endif

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
#include <authentication/udaServerSSL.h>
#endif
#include <csignal>
#include <ctime>
#include <pthread.h>

#include <authentication/auth_session.h>
#include <authentication/refusal_log.h>
#include <authentication/tls_mode.h>

namespace
{

// Exit status of a server process whose session was aborted by udaCancelAPI(),
// distinct from a normal closedown (0). uda@.service lists it in SuccessExitStatus=
// so that aborted instances are not reported as failed.
constexpr int SERVER_SESSION_ABORTED_EXIT = 128 + SIGURG;

// The server's original standard error, saved at start-up: during a plugin call fd 2 may point
// at the plugin's redirect file, which is not where the abort message belongs.
int abort_message_fd = -1;

// The thread that runs the server (the one that called enable_session_abort): the only one that holds SIGURG off
// while a request is received or a put is written (SessionAbortDeferral).
pthread_t abort_main_thread;

void abort_session(int)
{
    // Async-signal-safe throughout: no destructors, atexit handlers or stdio flushing.

    // The kernel delivers this process-directed signal to any thread that does not block it, such as a thread a plugin
    // created. Pass it on to the server's own thread and return: that thread acts on it when it is not deferring it, so
    // an abort never ends the server half-way through reading a request or writing a put.
    if (!pthread_equal(pthread_self(), abort_main_thread)) {
        const int saved_errno = errno; // the thread this interrupted may be about to read errno
        pthread_kill(abort_main_thread, SIGURG);
        errno = saved_errno;
        return;
    }

    static const char message[] = "UDA server: session aborted by client\n";
    ssize_t ignored = write(abort_message_fd >= 0 ? abort_message_fd : STDERR_FILENO, message, sizeof(message) - 1);
    (void)ignored;

    // Also stop processes started by the plugin (e.g. popen of a dump tool), which
    // otherwise run on after the server exits. Only when this server leads its own
    // process group (see enable_session_abort), so nothing outside it is signalled.
    if (getpgrp() == getpid()) {
        struct sigaction ignore = {};
        ignore.sa_handler = SIG_IGN;
        sigemptyset(&ignore.sa_mask);
        sigaction(SIGTERM, &ignore, nullptr);
        kill(0, SIGTERM);
    }
    _exit(SERVER_SESSION_ABORTED_EXIT);
}

// A client aborts its session by sending one TCP urgent byte on the connection;
// the kernel then raises SIGURG in the process that owns the socket. This server
// is started per connection (xinetd, or systemd Accept=yes) with the client
// socket on standard input. If that is not the case the session cannot be
// aborted early, and the server stops when the client connection closes.
void enable_session_abort()
{
    abort_main_thread = pthread_self();
    abort_message_fd = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
    struct sigaction action = {};
    action.sa_handler = abort_session;
    // The handler returns on a thread that is not the server's (it forwards the signal), so a slow system call there
    // (a plugin thread's read, write or fsync) must be restarted, not fail with EINTR.
    action.sa_flags = SA_RESTART;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGURG, &action, nullptr) == -1) {
        UDA_LOG(UDA_LOG_WARN, "Session abort disabled: sigaction(SIGURG) failed: %s\n", strerror(errno));
        return;
    }
    if (fcntl(STDIN_FILENO, F_SETOWN, getpid()) == -1) {
        UDA_LOG(UDA_LOG_WARN, "Session abort disabled: F_SETOWN on standard input failed: %s\n", strerror(errno));
        return;
    }
    // Lead a process group of our own, so that an abort can stop child processes
    // without signalling the launcher (xinetd/systemd start the server through a
    // wrapper script that leads the session). Fails harmlessly if this process
    // already leads a session, in which case it already leads its process group.
    if (getpgrp() != getpid() && setpgid(0, 0) == -1) {
        UDA_LOG(UDA_LOG_WARN, "Session abort will not stop child processes: setpgid failed: %s\n", strerror(errno));
    }
}

// Holds SIGURG (the client's session abort) pending while the server is receiving a request
// and, for a put, until its reply has been sent: an abort must not stop the server half-way
// through reading a request or writing a file, nor before the client has been told the put
// succeeded. Releasing it delivers any abort that arrived meanwhile.
class SessionAbortDeferral
{
  public:
    SessionAbortDeferral()
    {
        sigset_t urg;
        sigemptyset(&urg);
        sigaddset(&urg, SIGURG);
        sigset_t old;
        pthread_sigmask(SIG_BLOCK, &urg, &old);
        active_ = sigismember(&old, SIGURG) != 1; // already blocked by someone else: leave it alone
    }

    ~SessionAbortDeferral() { release(); }

    // Unblock SIGURG; a pending abort is delivered before this returns.
    void release()
    {
        if (active_) {
            active_ = false;
            sigset_t urg;
            sigemptyset(&urg);
            sigaddset(&urg, SIGURG);
            pthread_sigmask(SIG_UNBLOCK, &urg, nullptr);
        }
    }

    SessionAbortDeferral(const SessionAbortDeferral&) = delete;
    SessionAbortDeferral& operator=(const SessionAbortDeferral&) = delete;

  private:
    bool active_ = false;
};

} // namespace

//--------------------------------------------------------------------------------------
// static globals

constexpr int server_version = UDA_PROTOCOL_VERSION;
static int protocol_version = UDA_PROTOCOL_VERSION;
static int legacy_server_version = 6;
const static std::string server_uuid = uda::common::uuid::generate_random_uuid();

static LOGMALLOCLIST* log_malloc_list =
    nullptr; // List of all Heap Allocations for Data: Freed after data is dispatched
int malloc_source = UDA_MALLOC_SOURCE_NONE;

// Total amount sent for the last data request

static PLUGINLIST pluginList; // List of all data reader plugins (internal and external shared libraries)
ENVIRONMENT environment;      // Holds local environment variable values

static SOCKETLIST socket_list;

extern int serverSocket; // writer.cpp

// The reply to a request that asked for the batch layout (CLIENTFLAG_BATCH_REPLY, protocol version 11 and later;
// docs/protocol/protocol-11.md). An ordinary request leaves it as it is and gets the layout it always had.
struct BatchReply {
    bool extended = false;                 // Reply in the batch layout
    bool collect = false;                  // Report a failed request in its data block instead of failing the call
    int failed_index = -1;                 // The request a failed reply is attributed to; -1 if none
    std::vector<METADATA_BLOCK> metadata;  // Metadata of each request, when the client asked for it
    // Where each structured result's type definition sits in the request's type list, or -1 (structureTypeIndex.h)
    std::vector<std::ptrdiff_t> type_index;
};

static int startupServer(SERVER_BLOCK* server_block, ServerXdrStreams& streams, IoData* io_data, long long accepted_ms);
static int apply_landlock_policy(SERVER_BLOCK* server_block);

static int handleRequest(REQUEST_BLOCK* request_block, CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block,
                         METADATA_BLOCK* metadata_block, BatchReply& reply, ACTIONS* actions_desc, ACTIONS* actions_sig,
                         DATA_BLOCK_LIST* data_block_list, int* fatal, int* server_closedown,
                         uda::cache::UdaCache* cache, LOGSTRUCTLIST* log_struct_list, XDR* server_input,
                         const unsigned int* total_datablock_size, int* server_timeout,
                         USERDEFINEDTYPELIST* user_defined_type_list,
                         const uda::authentication::PayloadType& auth_payload,
                         const uda::authentication::AuthSession& auth_session, SessionAbortDeferral& abort_deferral);

static int doServerLoop(REQUEST_BLOCK* request_block, DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block,
                        SERVER_BLOCK* server_block, METADATA_BLOCK* metadata_block, ACTIONS* actions_desc,
                        ACTIONS* actions_sig, int* fatal, uda::cache::UdaCache* cache, LOGSTRUCTLIST* log_struct_list,
                        XDR* server_input, XDR* server_output, unsigned int* total_datablock_size,
                        int* server_tot_block_time, int* server_timeout,
                        const uda::authentication::PayloadType& auth_payload,
                        const uda::authentication::AuthSession& auth_session);

static int reportToClient(SERVER_BLOCK* server_block, DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block,
                          int trap1Err, METADATA_BLOCK* metadata_block, const BatchReply& reply,
                          LOGSTRUCTLIST* log_struct_list,
                          XDR* server_input, XDR* server_output, unsigned int* total_datablock_size,
                          USERDEFINEDTYPELIST* user_defined_type_list);

static int doServerClosedown(CLIENT_BLOCK* client_block, REQUEST_BLOCK* request_block, DATA_BLOCK_LIST* data_block_list,
                             int server_tot_block_time, int server_timeout);

#ifdef SECURITYENABLED
static int authenticateClient(CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block);
#else
static int handshakeClient(CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block, int* server_closedown,
                           LOGSTRUCTLIST* log_struct_list, XDR* server_input, XDR* server_output,
                           uda::authentication::PayloadType& auth_payload,
                           uda::authentication::AuthSession& auth_session);
#endif

//--------------------------------------------------------------------------------------
// Server Entry point

int udaServer(CLIENT_BLOCK client_block)
{
    // The server is started when a connection is accepted: the handshake deadline counts from here
    const long long accepted_ms = udaMonotonicMs();

    uda::PluginStreamRedirect redirect;
    redirect.activate();
    int err = 0;
    METADATA_BLOCK metadata_block = {};

    REQUEST_BLOCK request_block;
    SERVER_BLOCK server_block;

    ACTIONS actions_desc;
    ACTIONS actions_sig;

    LOGSTRUCTLIST log_struct_list;
    initLogStructList(&log_struct_list);

    int server_tot_block_time = 0;
    int server_timeout = TIMEOUT; // user specified Server Lifetime

    IoData io_data = {};
    io_data.server_tot_block_time = &server_tot_block_time;
    io_data.server_timeout = &server_timeout;
    ServerXdrStreams streams;

    uda::authentication::PayloadType auth_payload = uda::authentication::no_claims();
    uda::authentication::AuthSession auth_session;

    //-------------------------------------------------------------------------
    // Initialise the Error Stack & the Server Status Structure
    // Reinitialised after each logging action

    initUdaErrorStack();
    initServerBlock(&server_block, server_version);
    snprintf(server_block.DOI, STRING_LENGTH, "%s", server_uuid.c_str());
    initActions(&actions_desc); // There may be a Sequence of Actions to Apply
    initActions(&actions_sig);
    initRequestBlock(&request_block);

    // A cache entry does not record which caller it was made for, so it must not be served to a caller whose claims
    // may differ: with authentication on there is no server cache (see cache_allowed_with_authentication).
    const bool cache_allowed = uda::cache::cache_allowed_with_authentication(std::getenv("UDA_SERVER_AUTHENTICATION"));
    uda::cache::UdaCache* cache = cache_allowed ? uda::cache::open_cache() : nullptr;

    static unsigned int total_datablock_size = 0;

    if ((err = startupServer(&server_block, streams, &io_data, accepted_ms)) != 0) {
        return err;
    }
    if (!cache_allowed) {
        // Said here because the log is not open until startupServer() has run
        UDA_LOG(UDA_LOG_INFO, "The server cache is not used because UDA_SERVER_AUTHENTICATION is set\n");
    }
    XDR* server_input = streams.input();
    XDR* server_output = streams.output();

#ifdef SECURITYENABLED
    err = authenticateClient(&client_block, &server_block);
    uda::server::endHandshakeDeadline();
    int server_closedown = 0;
#else
    int server_closedown = 0;
    err = handshakeClient(&client_block, &server_block, &server_closedown, &log_struct_list, server_input,
                          server_output, auth_payload, auth_session);
#endif

    // Only a client that can abort its session (protocol 11, UDA 2.10) sends the urgent byte, and only once the
    // handshake has succeeded: a client that has not got that far, or an older one, cannot have meant it.
    if (!err && !server_closedown && client_block.version >= UDA_PROTOCOL_2_10) {
        // UDA_SERVER_SESSION_ABORT=0 leaves the urgent byte ignored, for a site that wants no abort handling
        // Unset (or empty) leaves it on; a value that is not a boolean turns it off, with a warning.
        const bool abort_enabled = uda::common::env_config::session_abort_enabled(
            [](const std::string& message) { UDA_LOG(UDA_LOG_WARN, "%s\n", message.c_str()); });
        if (abort_enabled) {
            enable_session_abort();
        } else {
            UDA_LOG(UDA_LOG_INFO, "Session abort disabled by UDA_SERVER_SESSION_ABORT\n");
        }
    }

    DATA_BLOCK_LIST data_block_list;
    data_block_list.count = 0;
    data_block_list.data = nullptr;

    if (!err && !server_closedown) {
        int fatal = 0;
        doServerLoop(&request_block, &data_block_list, &client_block, &server_block, &metadata_block, &actions_desc,
                     &actions_sig, &fatal, cache, &log_struct_list, server_input, server_output, &total_datablock_size,
                     &server_tot_block_time, &server_timeout, auth_payload, auth_session);
    }

    streams.close();
    if (const int cleanup_error = redirect.close(); cleanup_error != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, cleanup_error, std::strerror(cleanup_error));
    }
    err = doServerClosedown(&client_block, &request_block, &data_block_list, server_tot_block_time, server_timeout);

    return err;
}

int reportToClient(SERVER_BLOCK* server_block, DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block,
                   int trap1Err, METADATA_BLOCK* metadata_block, const BatchReply& reply,
                   LOGSTRUCTLIST* log_struct_list, XDR* server_input,
                   XDR* server_output, unsigned int* total_datablock_size, USERDEFINEDTYPELIST* user_defined_type_list)
{
    //----------------------------------------------------------------------------
    // Apply the client's transmission properties to the dimensions before anything is sent, so that a failure
    // (e.g. an invalid plugin compression model) is reported through the server block rather than truncating
    // the data record. udaGetData does not copy the client block into the data block on every return path,
    // and the protocol layer reads it from there.

    for (int i = 0; i < data_block_list->count; ++i) {
        DATA_BLOCK* data_block = &data_block_list->data[i];
        data_block->client_block = *client_block;
        // The block is made empty if its model is invalid, so the record cannot be truncated part way through
        checkDimsBeforeProcessing(data_block);
    }

    //----------------------------------------------------------------------------
    // Gather Server Error State: the header and the decision to skip the data payload below are both driven from it

    // A batch client reads the failure index only from a reply that says it failed: make sure this one does.
    // This must precede udaMoveErrorsToServerBlock so that the error it adds is moved into the server block.
    if (reply.extended && trap1Err != 0 && udaNumErrors() == 0 && server_block->idamerrorstack.nerrors == 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, trap1Err, "Unable to complete data request");
    }

    udaMoveErrorsToServerBlock(server_block, trap1Err);

    int err = 0;

    //------------------------------------------------------------------------------------------------
    // How much data to be sent?

    *total_datablock_size =
        countDataBlockListSize2(data_block_list, client_block, log_malloc_list, user_defined_type_list);

    printServerBlock(*server_block);

    //------------------------------------------------------------------------------------------------
    // Send the server block and all data in a single (minimal number) tcp packet

    int protocol_id = UDA_PROTOCOL_SERVER_BLOCK;

    if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                         server_block, protocol_version, log_struct_list, 0, malloc_source)) != 0) {
        UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Server Data Block #2\n");
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 11 Error (Sending Server Block #2)");
        return err;
    }

    UDA_LOG(UDA_LOG_DEBUG, "Server Block Sent to Client without error\n");

    err = server_block->error;

    if (err != 0) {
        UDA_LOG(UDA_LOG_DEBUG, "Error Forces Exiting of Server Error Trap #2 Loop\n");

        if (reply.extended) {
            // The request the error is attributed to, or -1
            if ((err = sendBatchFailureIndex(server_output, reply.failed_index)) != 0) {
                return err;
            }
        }

        // Send the Server Block and bypass sending data (there are none!)

        if (!xdrrec_endofrecord(server_output, 1)) {
            err = UDA_PROTOCOL_ERROR_7;
            UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Server Data Block #2\n");
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 7 Error (Server Block)");
            return err;
        }

        return err;
    }

    if (client_block->get_meta && !reply.extended) { // A batch reply sends the metadata with each result, below
        // Meta data sizes are already included by countDataBlockListSize2

        //----------------------------------------------------------------------------
        // Send the Data System Structure

        protocol_id = UDA_PROTOCOL_DATA_SYSTEM;

        if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                             &metadata_block->data_system, protocol_version, log_struct_list, 0, malloc_source)) != 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Data System Structure\n");
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 4 Error");
            return err;
        }

        //----------------------------------------------------------------------------
        // Send the System Configuration Structure

        protocol_id = UDA_PROTOCOL_SYSTEM_CONFIG;

        if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                             &metadata_block->system_config, protocol_version, log_struct_list, 0, malloc_source)) !=
            0) {
            UDA_LOG(UDA_LOG_DEBUG, "Problem Sending System Configuration Structure\n");
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 5 Error");
            return err;
        }

        //----------------------------------------------------------------------------
        // Send the Data Source Structure

        protocol_id = UDA_PROTOCOL_DATA_SOURCE;

        if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                             &metadata_block->data_source, protocol_version, log_struct_list, 0, malloc_source)) != 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Data Source Structure\n");
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 6 Error");
            return err;
        }

        //----------------------------------------------------------------------------
        // Send the Signal Structure

        protocol_id = UDA_PROTOCOL_SIGNAL;

        if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                             &metadata_block->signal_rec, protocol_version, log_struct_list, 0, malloc_source)) != 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Signal Structure\n");
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 7 Error");
            return err;
        }

        //----------------------------------------------------------------------------
        // Send the Signal Description Structure

        protocol_id = UDA_PROTOCOL_SIGNAL_DESC;

        if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                             &metadata_block->signal_desc, protocol_version, log_struct_list, 0, malloc_source)) != 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Signal Description Structure\n");
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 8 Error");
            return err;
        }

    } // End of Database Meta Data

    //----------------------------------------------------------------------------
    // Send the Data

    printDataBlockList(*data_block_list);
    UDA_LOG(UDA_LOG_DEBUG, "Sending Data Block Structure to Client\n");

    // client may be too old to handle CAPNP data, in which case it is sent back as a blob
    legacyCapnpFallback(data_block_list, protocol_version);

    if ((err = protocol2(server_output, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, nullptr, log_malloc_list,
                         user_defined_type_list, data_block_list, protocol_version, log_struct_list, 0,
                         malloc_source)) != 0) {
        UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Data Structure\n");
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 2 Error");
        return err;
    }

    if (reply.extended && client_block->get_meta) {
        // One slot per data block: whether the request has metadata (a failed one has none), then the records
        if ((err = sendBatchMetadata(server_output, data_block_list, reply.metadata.data(), log_malloc_list,
                                     user_defined_type_list, protocol_version, log_struct_list, malloc_source)) != 0) {
            return err;
        }
    }

    UDA_LOG(UDA_LOG_DEBUG, "Data Block Sent to Client\n");

    //----------------------------------------------------------------------------
    // Send the data in a single full TCP packet

    // ******* is this an extra XDR EOF ?????

    if (!xdrrec_endofrecord(server_output, 1)) {
        err = UDA_PROTOCOL_ERROR_7;
        addIdamError(UDA_CODE_ERROR_TYPE, "idamClient", err, "Protocol 7 Error (Server Block)");
        return err;
    }

    //------------------------------------------------------------------------------
    // Legacy Hierarchical Data Structures

    for (int i = 0; i < data_block_list->count; ++i) {
        DATA_BLOCK* data_block = &data_block_list->data[i];

        if (!(reply.collect && data_block->errcode != 0) && data_block->data_type == UDA_TYPE_COMPOUND &&
            data_block->opaque_type != UDA_OPAQUE_TYPE_UNKNOWN) { // (a failed request of a collecting reply has no data)
            if (data_block->opaque_type == UDA_OPAQUE_TYPE_XML_DOCUMENT) {
                protocol_id = UDA_PROTOCOL_META;
            } else {
                if (data_block->opaque_type == UDA_OPAQUE_TYPE_STRUCTURES ||
                    data_block->opaque_type == UDA_OPAQUE_TYPE_XDRFILE) {
                    protocol_id = UDA_PROTOCOL_STRUCTURES;
                } else {
                    protocol_id = UDA_PROTOCOL_EFIT;
                }
            }

            UDA_LOG(UDA_LOG_DEBUG, "Sending Hierarchical Data Structure to Client\n");

            if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                                 data_block, protocol_version, log_struct_list, 0, malloc_source)) != 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Server Side Protocol Error (Opaque Structure Type)");
                return err;
            }

            UDA_LOG(UDA_LOG_DEBUG, "Hierarchical Data Structure sent to Client\n");
        }
    }

    return err;
}

// Resolve and read one request of a batch reply, with the checks the legacy path applies to all requests together once
// every one has been read. Returns 0, or the error of the request, which is then also on the error stack.
static int fetchBatchItem(REQUEST_DATA* request, DATA_BLOCK* data_block, METADATA_BLOCK* metadata,
                          const CLIENT_BLOCK& client_block, ACTIONS* actions_desc, ACTIONS* actions_sig,
                          uda::cache::UdaCache* cache, LOGSTRUCTLIST* log_struct_list, unsigned int private_flags,
                          USERDEFINEDTYPELIST* user_defined_type_list,
                          const uda::authentication::PayloadType& auth_payload)
{
    initDataSource(&metadata->data_source);
    initSignal(&metadata->signal_rec);
    initSignalDesc(&metadata->signal_desc);

    int err = udaServerPlugin(request, &metadata->data_source, &metadata->signal_desc, &pluginList,
                              getServerEnvironment());
    if (err != 0) {
        return err;
    }

    // A cached copy has no metadata to send with it
    bool cache_hit = false;
    if (!client_block.get_meta) {
        auto* cached = cache_read(cache, request, log_malloc_list, user_defined_type_list, environment, 8,
                                  CLIENTFLAG_CACHE, log_struct_list, private_flags, malloc_source);
        if (cached != nullptr) {
            *data_block = *cached;
            free(cached);
            cache_hit = true;
        }
    }

    if (!cache_hit) {
        int depth = 0;
        const AUTH_PAYLOAD claims{ &auth_payload };
        err = udaGetData(&depth, request, client_block, data_block, &metadata->data_source, &metadata->signal_rec,
                         &metadata->signal_desc, actions_desc, actions_sig, &pluginList, log_malloc_list,
                         user_defined_type_list, &socket_list, protocol_version, &claims);
    }

    // A block whose dimensions cannot be sent is this request's failure, not the reply's: find out here, before the
    // block is cached and before server-side processing reads the models.
    if (err == 0) {
        err = checkDimsBeforeProcessing(data_block);
    }
    if (err == 0) {
        err = checkStructuresBeforeSending(data_block, log_malloc_list, user_defined_type_list);
    }

    if (err == 0 && !cache_hit) {
        cache_write(cache, request, data_block, log_malloc_list, user_defined_type_list, environment, 8,
                    CLIENTFLAG_CACHE, log_struct_list, private_flags, malloc_source);
    }

    // The legacy reply fails as a whole on any error recorded for any request, and so does this one for this request
    if (err == 0 && data_block->errcode != 0) {
        err = data_block->errcode;
        if (udaNumErrors() == 0) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, data_block->error_msg);
        }
    }
    if (err == 0 && udaNumErrors() != 0) {
        UDA_ERROR_STACK errors;
        errors.nerrors = 0;
        concatUdaError(&errors);
        err = errors.idamerror[0].code != 0 ? errors.idamerror[0].code : 999;
    }
    if (err != 0) {
        if (udaNumErrors() == 0) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Unable to fetch the requested data");
        }
        return err;
    }

    if ((client_block.get_dimdble || client_block.get_timedble || client_block.get_scalar) &&
        serverProcessing(client_block, data_block) != 0) {
        UDA_THROW_ERROR(779, "Server-Side Processing Error");
    }
    // (Every type can be passed to a client of protocol version 11 or later: no type check, as in the legacy path.)
    return 0;
}

// Read the requests of a batch reply in turn. A request that fails fails the call (the failure is attributed to it),
// or, if the client asked to collect, is recorded in its own data block and the rest go on.
static int fetchBatch(REQUEST_BLOCK* request_block, CLIENT_BLOCK* client_block, METADATA_BLOCK* scratch,
                      BatchReply& reply, DATA_BLOCK_LIST* data_block_list, ACTIONS* actions_desc,
                      ACTIONS* actions_sig, uda::cache::UdaCache* cache, LOGSTRUCTLIST* log_struct_list,
                      unsigned int private_flags, USERDEFINEDTYPELIST* user_defined_type_list,
                      const uda::authentication::PayloadType& auth_payload)
{
    for (int i = 0; i < request_block->num_requests; ++i) {
        REQUEST_DATA* request = &request_block->requests[i];
        DATA_BLOCK* data_block = &data_block_list->data[i];
        METADATA_BLOCK* metadata = client_block->get_meta ? &reply.metadata[i] : scratch;

        int err = fetchBatchItem(request, data_block, metadata, *client_block, actions_desc, actions_sig, cache,
                                 log_struct_list, private_flags, user_defined_type_list, auth_payload);
        if (err == 0) {
            reply.type_index[i] = structureTypeIndex(data_block, user_defined_type_list);
            continue;
        }
        if (!reply.collect) {
            reply.failed_index = i;
            return err; // The error stays on the stack for the reply
        }

        UDA_ERROR_STACK errors;
        errors.nerrors = 0;
        concatUdaError(&errors);
        REQUEST_BLOCK failed{1, request};
        udaErrorLog(*client_block, failed, &errors);
        closeUdaError(); // The error belongs to this request, not to the reply

        freeDataBlock(data_block);
        initDataBlock(data_block);
        // The item's code and message come from the first error recorded with a non-zero code: an error recorded
        // with code 0 must not make it a success. With none, the item's own failure code (and the first record's message, if there is one).
        const UDA_ERROR* recorded = nullptr;
        for (unsigned int e = 0; e < errors.nerrors && recorded == nullptr; ++e) {
            if (errors.idamerror[e].code != 0) {
                recorded = &errors.idamerror[e];
            }
        }
        data_block->errcode = recorded != nullptr ? recorded->code : err;
        snprintf(data_block->error_msg, sizeof(data_block->error_msg), "%s",
                 recorded != nullptr ? recorded->msg
                                     : errors.nerrors > 0 ? errors.idamerror[0].msg : "Unable to complete the data request");
        if (client_block->get_meta) {
            reply.metadata[i] = {};
        }
    }

    for (int i = 0; i < request_block->num_requests; ++i) {
        request_block->requests[i].function[0] = '\0';
    }
    return 0;
}

int handleRequest(REQUEST_BLOCK* request_block, CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block,
                  METADATA_BLOCK* metadata_block, BatchReply& reply, ACTIONS* actions_desc, ACTIONS* actions_sig,
                  DATA_BLOCK_LIST* data_block_list, int* fatal, int* server_closedown, uda::cache::UdaCache* cache,
                  LOGSTRUCTLIST* log_struct_list, XDR* server_input, const unsigned int* total_datablock_size,
                  int* server_timeout, USERDEFINEDTYPELIST* user_defined_type_list,
                  const uda::authentication::PayloadType& auth_payload,
                  const uda::authentication::AuthSession& auth_session, SessionAbortDeferral& abort_deferral)
{
    UDA_LOG(UDA_LOG_DEBUG, "Start of Server Error Trap #1 Loop\n");

    //----------------------------------------------------------------------------
    // Client and Server States
    //
    // Errors: Fatal to Data Access
    //       Pass Back and Await Client Instruction

    int err = 0;

    // Normally the block is already empty here (the handshake scrubbed it and later token blocks are dropped
    // undecoded), and initClientBlock zeroes it. Scrub it first anyway, so that nothing a decode left behind is orphaned.
    uda::server::scrub_authentication_block(client_block);

    initClientBlock(client_block, 0, "");

    UDA_LOG(UDA_LOG_DEBUG, "Waiting to receive Client Block\n");

    // An abort arriving while the request is being received waits until abort_deferral is released:
    // right after receipt for a get, after the reply has been sent for a put (see doServerLoop).

    // Receive the Client Block, request block and putData block

    if (!xdrrec_skiprecord(server_input)) {
        *fatal = 1;
        UDA_THROW_ERROR(UDA_PROTOCOL_ERROR_5, "Protocol 5 Error (Client Block)");
    }

    int protocol_id = UDA_PROTOCOL_CLIENT_BLOCK;

    if ((err = protocol2(server_input, protocol_id, XDR_RECEIVE, nullptr, log_malloc_list, user_defined_type_list,
                         client_block, protocol_version, log_struct_list, 0, malloc_source)) != 0) {
        UDA_LOG(UDA_LOG_DEBUG, "Problem Receiving Client Data Block\n");

        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 10 Error (Receiving Client Block)");
        concatUdaError(&server_block->idamerrorstack); // Update Server State with Error Stack
        closeUdaError();

        *fatal = 1;
        return err;
    }

    // A token block here is dropped, not read (discard mode is on): leave the block empty for plugins
    uda::server::scrub_authentication_block(client_block);

    // From here on any reply, an error reply included, is in the layout the client asked for. The client sets the
    // batch flags only if the peers use protocol version 11 or later, and a server cannot be older than its client.
    reply.extended = client_block->version >= UDA_PROTOCOL_2_10 &&
                     (client_block->clientFlags & CLIENTFLAG_BATCH_REPLY) != 0;
    reply.collect = reply.extended && (client_block->clientFlags & CLIENTFLAG_BATCH_COLLECT) != 0;

    // The session is bounded by the token as well as by the connection: it lasts for the
    // lifetime of the connection or the lifetime of the token, whichever is shorter.
    //
    // This is checked here, having just received the request, rather than before the
    // server blocks waiting for one. The server can sit idle for minutes between
    // requests, so a check made before the wait is a check against a time that has since
    // passed — and it would serve one more request on an expired token.
    //
    // The expiry comes from the token verified at the handshake, not from whatever the
    // client last sent: a later token is not decoded at all, let alone trusted.
    //
    // A client that is closing down is not refused: it is leaving anyway, the closedown
    // test below handles it, and replying would write to a socket it has already closed.
    const bool client_closing = client_block->timeout == 0 || (client_block->clientFlags & CLIENTFLAG_CLOSEDOWN);
    if (!client_closing && auth_session.expired(std::time(nullptr))) {
        AUTH_LOG(UDA_LOG_INFO, "Auth: bearer token for this session has expired; closing the connection\n");
        {
            using namespace uda::authentication;
            auto rec = client_refusal(
                RefusalStage::OidcAuth, RefusalReason::OidcTokenExpired, UDA_AUTH_ERR_TOKEN_EXPIRED,
                "Session token expired mid-connection; connection closed", client_block->version, client_block->uid);
            // The token was verified at the handshake, so its sub is trustworthy here
            rec.oidc_sub = verified_sub(auth_payload);
            record_refused_request(rec);
        }
        *server_closedown = 1;
        UDA_THROW_ERROR(UDA_AUTH_ERR_TOKEN_EXPIRED,
                        "The bearer token for this session has expired; reconnect with a new token");
    }

    *server_timeout = client_block->timeout;                 // User specified Server Lifetime
    unsigned int private_flags = client_block->privateFlags; // Server to Server flags
    unsigned int clientFlags = client_block->clientFlags;    // Client set flags
    int altRank = client_block->altRank;                     // Rank of Alternative source

    // Protocol Version: Lower of the client and server version numbers
    // This defines the set of elements within data structures passed between client and server
    // Must be the same on both sides of the socket

    protocol_version = server_version;
    if (client_block->version < server_version) {
        protocol_version = client_block->version;
    }

    // The client request may originate from a server.
    // Is the Originating server an externally facing server? If so then switch to this mode: preserve local access
    // policy

    if (!environment.external_user && (private_flags & PRIVATEFLAG_EXTERNAL)) {
        environment.external_user = 1;
    }

    UDA_LOG(UDA_LOG_DEBUG, "client protocolVersion %d\n", protocol_version);
    UDA_LOG(UDA_LOG_DEBUG, "private_flags %d\n", private_flags);
    UDA_LOG(UDA_LOG_DEBUG, "udaClientFlags  %d\n", clientFlags);
    UDA_LOG(UDA_LOG_DEBUG, "altRank      %d\n", altRank);
    UDA_LOG(UDA_LOG_DEBUG, "external?    %d\n", environment.external_user);

    if (server_block->idamerrorstack.nerrors > 0) {
        server_block->error = server_block->idamerrorstack.idamerror[0].code;
        strcpy(server_block->msg, server_block->idamerrorstack.idamerror[0].msg);
    }

    // Test the client version is compatible with this server version

    if (protocol_version > server_version) {
        UDA_THROW_ERROR(999, "Protocol Error: Client API Version is Newer than the Server Version");
    }

    if (*fatal) {
        if (server_block->idamerrorstack.nerrors > 0) {
            err = server_block->idamerrorstack.idamerror[0].code;
        } else {
            err = 1;
        }
        return err; // Manage the Fatal Server State
    }

    // Test for an immediate CLOSEDOWN instruction

    if (client_block->timeout == 0 || (client_block->clientFlags & CLIENTFLAG_CLOSEDOWN)) {
        *server_closedown = 1;
        return err;
    }

    //-------------------------------------------------------------------------
    // Client Request
    //
    // Errors: Fatal to Data Access
    //       Pass Back and Await Client Instruction

    if ((err = protocol2(server_input, UDA_PROTOCOL_REQUEST_BLOCK, XDR_RECEIVE, nullptr, log_malloc_list,
                         user_defined_type_list, request_block, protocol_version, log_struct_list, private_flags,
                         malloc_source)) != 0) {
        UDA_THROW_ERROR(err, "Protocol 1 Error (Receiving Client Request)");
    }

    UDA_LOG(UDA_LOG_DEBUG, "Request Block Received\n");

    printClientBlock(*client_block);
    printServerBlock(*server_block);
    printRequestBlock(*request_block);

    data_block_list->count = request_block->num_requests;
    data_block_list->data = (DATA_BLOCK*)calloc(data_block_list->count, sizeof(DATA_BLOCK));
    if (data_block_list->data == nullptr && data_block_list->count > 0) {
        data_block_list->count = 0;
        UDA_THROW_ERROR(ERROR_ALLOCATING_HEAP, "Unable to allocate the data blocks of the request");
    }

    //------------------------------------------------------------------------------------------------------------------
    // Prepend Proxy Host to Source to redirect client request

    /*! On parallel clusters where nodes are connected together on a private network, only the master node may have
     * access to external data sources. Cluster nodes can access these external sources via an UDA server running on
     * the master node.
     * This server acts as a proxy server. It simply redirects requests to other external UDA servers. To facilitate
     * this redirection, each access request source string must be prepended with "UDA::host:port/" within the proxy
     * server.
     * The host:port component is defined by the system administrator via an environment variable "UDA_PROXY".
     * Clients don't need to specifiy redirection via a Proxy - it's automatic if the UDA_PROXY environment variable
     * is defined.
     * No prepending is done if the source is already a redirection, i.e. it begins "UDA::".
     *
     * The name of the proxy reirection plugin is UDA by default but may be changed using the environment variable
     * UDA_PROXYPLUGINNAME
     */

#ifdef PROXYSERVER

    // Name of the Proxy plugin

    char* proxyNameDefault = "UDA";
    char* proxyName = nullptr;

    char work[STRING_LENGTH];

    if ((proxyName = getenv("UDA_PROXYPLUGINNAME")) == nullptr)
        proxyName = proxyNameDefault;

    // Check string length compatibility

    if (strlen(request_block->source) >=
        (STRING_LENGTH - 1 - strlen(proxyName) - strlen(environment.server_proxy) - strlen(request_block->api_delim))) {
        UDA_THROW_ERROR(999, "PROXY redirection: The source argument string is too long!");
    }

    // Prepend the client request and test for a redirection request via the proxy's plugin

    if (request_block->api_delim[0] != '\0') {
        sprintf(work, "%s%s", proxyName, request_block->api_delim);
    } else {
        sprintf(work, "%s%s", proxyName, environment.api_delim);
    }

    if (strncasecmp(request_block->source, work, strlen(work)) != 0) {
        // Not a recognised redirection so prepending is necessary

        // Has a proxy host been specified in the server startup script? If not assume the plugin has a default host and
        // port

        if (environment.server_proxy[0] == '\0') {
            if (request_block->api_delim[0] != '\0') {
                sprintf(work, "%s%s%s", proxyName, request_block->api_delim, request_block->source);
            } else {
                sprintf(work, "%s%s%s", proxyName, environment.api_delim, request_block->source);
            }

            strcpy(request_block->source, work);

        } else { // UDA::host.port/source

            // Check the Server Version is Compatible with the Originating client version ?

            if (client_block->version < 6) {
                UDA_THROW_ERROR(
                    999,
                    "PROXY redirection: Originating Client Version not compatible with the PROXY server interface.");
            }

            // Test for Proxy calling itself indirectly => potential infinite loop
            // The UDA Plugin strips out the host and port data from the source so the originating server details are
            // never passed. Primitive test as the same IP address can be mapped to different names! Should pass on the
            // number of redirections and cap the limit!

            if (environment.server_this[0] != '\0') {
                if (request_block->api_delim[0] != '\0') {
                    sprintf(work, "%s%s%s", proxyName, request_block->api_delim, environment.server_this);
                } else {
                    sprintf(work, "%s%s%s", proxyName, environment.api_delim, environment.server_this);
                }

                if (strstr(request_block->source, work) != nullptr) {
                    UDA_THROW_ERROR(
                        999,
                        "PROXY redirection: The PROXY is calling itself - Recursive server calls are not advisable!");
                }
            }

            // Prepend the redirection UDA server details and replace the original

            if (request_block->source[0] == '/') {
                if (request_block->api_delim[0] != '\0')
                    sprintf(work, "%s%s%s%s", proxyName, request_block->api_delim, environment.server_proxy,
                            request_block->source);
                else
                    sprintf(work, "%s%s%s%s", proxyName, environment.api_delim, environment.server_proxy,
                            request_block->source);
            } else {
                if (request_block->api_delim[0] != '\0')
                    sprintf(work, "%s%s%s/%s", proxyName, request_block->api_delim, environment.server_proxy,
                            request_block->source);
                else
                    sprintf(work, "%s%s%s/%s", proxyName, environment.api_delim, environment.server_proxy,
                            request_block->source);
            }
            strcpy(request_block->source, work);
        }

        UDA_LOG(UDA_LOG_DEBUG, "PROXY Redirection to %s avoiding %s\n", environment.server_proxy,
                environment.server_this);
        UDA_LOG(UDA_LOG_DEBUG, "plugin: %s\n", proxyName);
        UDA_LOG(UDA_LOG_DEBUG, "source: %s\n", request_block->source);
    }

#else

    for (int i = 0; i < request_block->num_requests; ++i) {
        REQUEST_DATA* request = &request_block->requests[i];

        std::string work;
        if (request->api_delim[0] != '\0') {
            work = fmt::format("UDA{}", request->api_delim);
        } else {
            work = fmt::format("UDA{}", environment.api_delim);
        }

        if (environment.server_proxy[0] != '\0' && strncasecmp(request->source, work.c_str(), work.size()) != 0) {

            // Check the Server Version is Compatible with the Originating client version ?

            if (client_block->version < 6) {
                UDA_THROW_ERROR(
                    999,
                    "PROXY redirection: Originating Client Version not compatible with the PROXY server interface.");
            }

            // Test for Proxy calling itself indirectly => potential infinite loop
            // The UDA Plugin strips out the host and port data from the source so the originating server details are
            // never passed.

            if (request->api_delim[0] != '\0') {
                work = fmt::format("UDA{}{}", request->api_delim, environment.server_this);
            } else {
                work = fmt::format("UDA{}{}", environment.api_delim, environment.server_this);
            }

            if (strstr(request->source, work.c_str()) != nullptr) {
                UDA_THROW_ERROR(
                    999, "PROXY redirection: The PROXY is calling itself - Recursive server calls are not advisable!");
            }

            // Check string length compatibility

            if (strlen(request->source) >=
                (STRING_LENGTH - 1 - strlen(environment.server_proxy) - 4 + strlen(request->api_delim))) {
                UDA_THROW_ERROR(999, "PROXY redirection: The source argument string is too long!");
            }

            // Prepend the redirection UDA server details

            if (request->api_delim[0] != '\0') {
                work = fmt::format("UDA{}{}/{}", request->api_delim, environment.server_proxy, request->source);
            } else {
                work = fmt::format("UDA{}{}/{}", environment.api_delim, environment.server_proxy, request->source);
            }

            strcpy(request->source, work.c_str());

            UDA_LOG(UDA_LOG_DEBUG, "PROXY Redirection to %s\n", environment.server_proxy);
            UDA_LOG(UDA_LOG_DEBUG, "source: %s\n", request->source);
        }
    }
#endif

    //----------------------------------------------------------------------
    // Write to the Access Log

    udaAccessLog(TRUE, *client_block, *request_block, *server_block, *total_datablock_size);

    //----------------------------------------------------------------------
    // Initialise Data Structures

    initDataSource(&metadata_block->data_source);
    initSignalDesc(&metadata_block->signal_desc);
    initSignal(&metadata_block->signal_rec);

    //----------------------------------------------------------------------------------------------
    // If this is a PUT request then receive the putData structure

    for (int i = 0; i < request_block->num_requests; ++i) {
        REQUEST_DATA* request = &request_block->requests[i];

        initPutDataBlockList(&request->putDataBlockList);

        if (request->put) {
            if ((err = protocol2(server_input, UDA_PROTOCOL_PUTDATA_BLOCK_LIST, XDR_RECEIVE, nullptr, log_malloc_list,
                                 user_defined_type_list, &request->putDataBlockList, protocol_version, log_struct_list,
                                 private_flags, malloc_source)) != 0) {
                if (err == UDA_AMBIGUOUS_LONG) {
                    UDA_THROW_ERROR(err, uda::AMBIGUOUS_LONG_FROM_CLIENT);
                }
                UDA_THROW_ERROR(err, "Protocol 1 Error (Receiving Client putDataBlockList)");
            }

            UDA_LOG(UDA_LOG_DEBUG, "putData Block List Received\n");
            UDA_LOG(UDA_LOG_DEBUG, "Number of PutData Blocks: %d\n", request->putDataBlockList.blockCount);
        }
    }

    // Flush (mark as at EOF) the input socket buffer: no more data should be read from this point

    xdrrec_eof(server_input);

    UDA_LOG(UDA_LOG_DEBUG, "****** Incoming tcp packet received without error. Accessing data.\n");

    bool is_put = false;
    for (int i = 0; i < request_block->num_requests; ++i) {
        is_put = is_put || request_block->requests[i].put;
    }
    if (!is_put) {
        abort_deferral.release(); // a pending abort takes effect now, before the plugin runs
    }

    reply.type_index.assign(request_block->num_requests, -1);

    if (reply.extended) {
        if (client_block->get_meta) {
            reply.metadata.assign(request_block->num_requests, METADATA_BLOCK{});
        }
        err = fetchBatch(request_block, client_block, metadata_block, reply, data_block_list, actions_desc, actions_sig,
                         cache, log_struct_list, private_flags, user_defined_type_list, auth_payload);
        UDA_LOG(UDA_LOG_DEBUG, "Batch of %d requests read: error %d\n", request_block->num_requests, err);
        return err;
    }

    //----------------------------------------------------------------------------------------------
    // Decode the API Arguments: determine appropriate data plug-in to use
    // Decide on Authentication procedure

    for (int i = 0; i < request_block->num_requests; ++i) {
        auto request = &request_block->requests[i];
        if (protocol_version >= 6) {
            if ((err = udaServerPlugin(request, &metadata_block->data_source, &metadata_block->signal_desc, &pluginList,
                                       getServerEnvironment())) != 0) {
                return err;
            }
        } else {
            if ((err = udaServerLegacyPlugin(request, &metadata_block->data_source, &metadata_block->signal_desc)) !=
                0) {
                return err;
            }
        }
    }

    //------------------------------------------------------------------------------------------------
    // Query the Database: Internal or External Data Sources
    // Read the Data or Create the Composite/Derived Data
    // Apply XML Actions to Data

    int first_err = 0; // a later request that succeeds must not hide the failure of an earlier one

    for (int i = 0; i < request_block->num_requests; ++i) {
        auto request = &request_block->requests[i];

        auto cache_block = cache_read(cache, request, log_malloc_list, user_defined_type_list, environment, 8,
                                      CLIENTFLAG_CACHE, log_struct_list, private_flags, malloc_source);
        if (cache_block != nullptr) {
            data_block_list->data[i] = *cache_block;
            reply.type_index[i] = structureTypeIndex(&data_block_list->data[i], user_defined_type_list);
            continue;
        }

        DATA_BLOCK* data_block = &data_block_list->data[i];
        int depth = 0;
        const AUTH_PAYLOAD claims{ &auth_payload };
        err = udaGetData(&depth, request, *client_block, data_block, &metadata_block->data_source,
                         &metadata_block->signal_rec, &metadata_block->signal_desc, actions_desc, actions_sig,
                         &pluginList, log_malloc_list, user_defined_type_list, &socket_list, protocol_version,
                         &claims);

        if (err != 0) {
            // A plugin can fail after setting the rank and before allocating the dimensions (readHDF5Att does), which
            // leaves rank > 0 with dims == nullptr. Make the block safe to validate, print and report before anything
            // reads its dimensions: the plugin's own error is already on the error stack, and nothing is cached.
            prepareDimsForClient(data_block);
            first_err = first_err != 0 ? first_err : err;
            reply.type_index[i] = structureTypeIndex(data_block, user_defined_type_list);
            continue;
        }

        if ((err = checkStructuresBeforeSending(data_block, log_malloc_list, user_defined_type_list)) != 0) {
            first_err = first_err != 0 ? first_err : err;
            reply.type_index[i] = structureTypeIndex(data_block, user_defined_type_list);
            continue;    // the error is on the error stack, and nothing is cached
        }

        // Serialising a block whose dimension model is invalid fails part way through the record, and the writer does
        // not check, so a truncated entry would be cached. The invalid block is reported to the client instead.
        bool dims_valid = true;
        for (unsigned int k = 0; k < data_block->rank; ++k) {
            if (validateDim(&data_block->dims[k]) != 0) {
                dims_valid = false;
            }
        }
        if (dims_valid) {
            cache_write(cache, request, data_block, log_malloc_list, user_defined_type_list, environment, 8,
                        CLIENTFLAG_CACHE, log_struct_list, private_flags, malloc_source);
        }
        reply.type_index[i] = structureTypeIndex(data_block, user_defined_type_list);
    }
    err = first_err;

    // A request that came after a structured one may have moved the type list: server-side processing below reads
    // the definitions
    rebindStructureTypes(reply.type_index, data_block_list, user_defined_type_list);

    for (int i = 0; i < request_block->num_requests; ++i) {
        request_block->requests[i].function[0] = '\0';
    }

    DATA_SOURCE* data_source = &metadata_block->data_source;
    SIGNAL_DESC* signal_desc = &metadata_block->signal_desc;
    UDA_LOG(UDA_LOG_DEBUG,
            "======================== ******************** ==========================================\n");
    UDA_LOG(UDA_LOG_DEBUG, "Archive      : %s \n", data_source->archive);
    UDA_LOG(UDA_LOG_DEBUG, "Device Name  : %s \n", data_source->device_name);
    UDA_LOG(UDA_LOG_DEBUG, "Signal Name  : %s \n", signal_desc->signal_name);
    UDA_LOG(UDA_LOG_DEBUG, "File Path    : %s \n", data_source->path);
    UDA_LOG(UDA_LOG_DEBUG, "File Name    : %s \n", data_source->filename);
    UDA_LOG(UDA_LOG_DEBUG, "Pulse Number : %d \n", data_source->exp_number);
    UDA_LOG(UDA_LOG_DEBUG, "Pass Number  : %d \n", data_source->pass);
    //    UDA_LOG(UDA_LOG_DEBUG, "Recursive #  : %d \n", depth);
    printRequestBlock(*request_block);
    printDataSource(*data_source);
    printSignal(metadata_block->signal_rec);
    printSignalDesc(*signal_desc);
    printDataBlockList(*data_block_list);
    printIdamErrorStack();
    UDA_LOG(UDA_LOG_DEBUG,
            "======================== ******************** ==========================================\n");

    if (err != 0)
        return err;

    //------------------------------------------------------------------------------------------------
    // Server-Side Data Processing

    if (client_block->get_dimdble || client_block->get_timedble || client_block->get_scalar) {
        for (int i = 0; i < data_block_list->count; ++i) {
            DATA_BLOCK* data_block = &data_block_list->data[i];
            if (int dim_err = checkDimsBeforeProcessing(data_block)) {
                return dim_err;
            }
            if (serverProcessing(*client_block, data_block) != 0) {
                UDA_THROW_ERROR(779, "Server-Side Processing Error");
            }
        }
    }

    //----------------------------------------------------------------------------
    // Check the Client can receive the data type: Version dependent
    // Otherwise inform the client via the server state block

    for (int i = 0; i < data_block_list->count; ++i) {
        DATA_BLOCK* data_block = &data_block_list->data[i];

        if (protocol_version < 6 && data_block->data_type == UDA_TYPE_STRING) {
            data_block->data_type = UDA_TYPE_CHAR;
        }

        if (data_block->data_n > 0 && (protocolVersionTypeTest(protocol_version, data_block->data_type) ||
                                       protocolVersionTypeTest(protocol_version, data_block->error_type))) {
            UDA_THROW_ERROR(
                999,
                "The Data has a type that cannot be passed to the Client: A newer client library version is required.");
        }

        if (data_block->rank > 0) {
            DIMS dim;
            for (unsigned int j = 0; j < data_block->rank; j++) {
                dim = data_block->dims[j];
                if (protocolVersionTypeTest(protocol_version, dim.data_type) ||
                    protocolVersionTypeTest(protocol_version, dim.error_type)) {
                    UDA_THROW_ERROR(999, "A Coordinate Data has a numerical type that cannot be passed to the Client: "
                                         "A newer client library version is required.");
                }
            }
        }
    }

    //----------------------------------------------------------------------------
    // End of Error Trap #1
    // If an error has occued within this trap, then a problem occured accessing data
    // The server block should be returned with the error stack

    return err;
}

static void destroyRequestTypeList(USERDEFINEDTYPELIST* types)
{
    freeUserDefinedTypeList(types);
    std::free(types);
}

int doServerLoop(REQUEST_BLOCK* request_block, DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block,
                 SERVER_BLOCK* server_block, METADATA_BLOCK* metadata_block, ACTIONS* actions_desc,
                 ACTIONS* actions_sig, int* fatal, uda::cache::UdaCache* cache, LOGSTRUCTLIST* log_struct_list,
                 XDR* server_input, XDR* server_output, unsigned int* total_datablock_size, int* server_tot_block_time,
                 int* server_timeout, const uda::authentication::PayloadType& auth_payload,
                 const uda::authentication::AuthSession& auth_session)
{
    int err = 0;

    int next_protocol;

    do {
        UDA_LOG(UDA_LOG_DEBUG, "Start of Server Wait Loop\n");

        USERDEFINEDTYPELIST* types = nullptr;
        getInitialUserDefinedTypeList(&types);
        std::unique_ptr<USERDEFINEDTYPELIST, decltype(&destroyRequestTypeList)> request_types{types,
                                                                                              destroyRequestTypeList};
        printUserDefinedTypeList(*request_types);

        log_malloc_list = (LOGMALLOCLIST*)malloc(sizeof(LOGMALLOCLIST));
        initLogMallocList(log_malloc_list);

        // Held while the request is received and, for a put, until the reply has been sent.
        SessionAbortDeferral abort_deferral;

        int server_closedown = 0;
        BatchReply reply;
        err = handleRequest(request_block, client_block, server_block, metadata_block, reply, actions_desc, actions_sig,
                            data_block_list, fatal, &server_closedown, cache, log_struct_list, server_input,
                            total_datablock_size, server_timeout, request_types.get(), auth_payload,
                            auth_session, abort_deferral);
        rebindStructureTypes(reply.type_index, data_block_list, request_types.get());

        // Reset server block time to zero so that we only kill the server after TIMEOUT minutes of inactivity
        *server_tot_block_time = 0;

        if (server_closedown) {
            // A closedown carrying an error means the server is ending the session for a
            // reason the client needs to know — an expired session token, say. Say so
            // before closing, or the client sees only a dropped socket and reports
            // "No Data waiting at Socket", which explains nothing.
            if (err != 0) {
                reportToClient(server_block, data_block_list, client_block, err, metadata_block, reply, log_struct_list,
                               server_input, server_output, total_datablock_size, request_types.get());
            }
            break;
        }

        UDA_LOG(UDA_LOG_DEBUG, "Handle Request Error: %d [%d]\n", err, *fatal);

        err = reportToClient(server_block, data_block_list, client_block, err, metadata_block, reply, log_struct_list,
                             server_input, server_output, total_datablock_size, request_types.get());

        abort_deferral.release(); // the reply is sent: a pending abort takes effect now

        UDA_LOG(UDA_LOG_DEBUG, "Data structures sent to client\n");
        UDA_LOG(UDA_LOG_DEBUG, "Report To Client Error: %d [%d]\n", err, *fatal);

        udaAccessLog(FALSE, *client_block, *request_block, *server_block, *total_datablock_size);

        err = 0;
        next_protocol = UDA_PROTOCOL_SLEEP;
        UDA_LOG(UDA_LOG_DEBUG, "Next Protocol %d Received\n", next_protocol);

        //----------------------------------------------------------------------------
        // Free Data Block Heap Memory

        request_types.reset();

        freeMallocLogList(log_malloc_list);
        free(log_malloc_list);
        log_malloc_list = nullptr;

        UDA_LOG(UDA_LOG_DEBUG, "freeDataBlockList\n");
        freeDataBlockList(data_block_list);

        UDA_LOG(UDA_LOG_DEBUG, "freeActions\n");
        freeActions(actions_desc);

        UDA_LOG(UDA_LOG_DEBUG, "freeActions\n");
        freeActions(actions_sig);

        freeRequestBlock(request_block);

        //----------------------------------------------------------------------------
        // Write the Error Log Record & Free Error Stack Heap

        UDA_LOG(UDA_LOG_DEBUG, "concatUdaError\n");
        concatUdaError(&server_block->idamerrorstack); // Update Server State with Error Stack

        UDA_LOG(UDA_LOG_DEBUG, "closeUdaError\n");
        closeUdaError();

        UDA_LOG(UDA_LOG_DEBUG, "udaErrorLog\n");
        udaErrorLog(*client_block, *request_block, &server_block->idamerrorstack);

        UDA_LOG(UDA_LOG_DEBUG, "closeUdaError\n");
        closeUdaError();

        UDA_LOG(UDA_LOG_DEBUG, "initServerBlock\n");
        initServerBlock(server_block, server_version);
        snprintf(server_block->DOI, STRING_LENGTH, "%s", server_uuid.c_str());

        //----------------------------------------------------------------------------
        // Server Wait Loop

    } while (err == 0 && next_protocol == UDA_PROTOCOL_SLEEP && !*fatal);

    return err;
}

int doServerClosedown(CLIENT_BLOCK* client_block, REQUEST_BLOCK* request_block, DATA_BLOCK_LIST* data_block_list,
                      int server_tot_block_time, int server_timeout)
{
    //----------------------------------------------------------------------------
    // Server Destruct.....

    UDA_LOG(UDA_LOG_DEBUG, "Server Shutting Down\n");
    if (server_tot_block_time > udaIdleLimitMs(server_timeout)) {
        UDA_LOG(UDA_LOG_DEBUG, "Server Timeout after %d secs\n", server_timeout);
    }

    //----------------------------------------------------------------------------
    // Write the Error Log Record & Free Error Stack Heap

    udaErrorLog(*client_block, *request_block, nullptr);
    closeUdaError();

    //----------------------------------------------------------------------------
    // Free Data Block Heap Memory in case by-passed

    freeDataBlockList(data_block_list);

    //----------------------------------------------------------------------------
    // Free Plugin List and Close all open library entries

    freePluginList(&pluginList);

    freeMallocLogList(log_malloc_list);
    free(log_malloc_list);
    log_malloc_list = nullptr;

    //----------------------------------------------------------------------------
    // Close the Logs

    fflush(nullptr);

    udaCloseLogging();
    closeAuthLog();
    uda::authentication::close_refusal_log();

    //----------------------------------------------------------------------------
    // Close the SSL binding and context

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
    closeUdaServerSSL();
#endif

    //----------------------------------------------------------------------------
    // Close the Socket Connections to Other Data Servers

    closeServerSockets(&socket_list);

    //----------------------------------------------------------------------------
    // Wait for client to receive returned server state

    return 0;
}

#ifdef SECURITYENABLED
int authenticateClient(CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block)
{
    static int authenticationNeeded = 1; // No data access until this is set TRUE

    initClientBlock(client_block, 0, "");

    if (authenticationNeeded && protocolVersion >= UDA_SECURITY_VERSION) {
        // User or intermediate server Must Authenticate
        // If the request is passed on through a chain of servers, user#2 authentication occurs within the external
        // server. An authentication structure is passed back from the server to the client

        // Receive the client_block
        // Test data validity of certificate
        // Test certificate signature                        => has a valid certificate (not proof of authentication)
        // Decrypt token A with the server private key
        // Encrypt token A with the client public key
        // Generate new token B and encrypt with the client public key

        int err = 0;
        if ((err = serverAuthentication(client_block, server_block, SERVER_DECRYPT_CLIENT_TOKEN)) != 0) {
            UDA_THROW_ERROR(err, "Client or Server Authentication Failed #2");
        }

        if ((err = serverAuthentication(client_block, server_block, SERVER_ENCRYPT_CLIENT_TOKEN)) != 0) {
            UDA_THROW_ERROR(err, "Client or Server Authentication Failed #3");
        }

        // Send the server_block

        if ((err = serverAuthentication(client_block, server_block, SERVER_ISSUE_TOKEN)) != 0) {
            UDA_THROW_ERROR(err, "Client or Server Authentication Failed #4");
        }

        // Receive the client_block
        // Decrypt token B with the server private key                => Proof Client has valid private key == client
        // authenticated Test token B identical to that sent in step 4 Generate a new token B and encrypt with the
        // client public key    => maintain mutual authentication Send the server_block

        if ((err = serverAuthentication(client_block, server_block, SERVER_VERIFY_TOKEN)) != 0) {
            UDA_THROW_ERROR(err, "Client or Server Authentication Failed #7");
        }

        authenticationNeeded = 0;
    }

    return 0;
}
#endif

// Reports a handshake step that failed because the handshake deadline had passed. False if that is not why it failed.
static bool handshake_timed_out(uda::authentication::RefusalStage stage, const char* doing, int err,
                                const CLIENT_BLOCK& client_block)
{
    if (!uda::server::handshakeDeadlineExpired()) {
        return false;
    }
    using namespace uda::authentication;
    const std::string message = uda::server::handshakeTimeoutMessage(doing);
    UDA_LOG(UDA_LOG_ERROR, "Closing the connection: %s\n", message.c_str());
    record_refused_request(client_refusal(stage, RefusalReason::HandshakeTimeout, err, message, client_block.version));
    return true;
}

int handshakeClient(CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block, int* server_closedown,
                    LOGSTRUCTLIST* log_struct_list, XDR* server_input, XDR* server_output,
                    uda::authentication::PayloadType& auth_payload, uda::authentication::AuthSession& auth_session)
{
    // Exchange version details - once only

    initClientBlock(client_block, 0, "");

    // The handshake is the only message whose bearer token is read, and only by a server that verifies tokens: any
    // other server drops the payload without storing it. However the handshake ends, the block is scrubbed and later
    // copies are dropped, so plugins never see the token (see auth_block_scrub.h).
    udaDiscardAuthenticationPayload(!uda::server::serverAuthConfigured());
    uda::server::AuthBlockScrubGuard auth_block_scrub{client_block};

    // Receive the client block, respecting earlier protocol versions

    UDA_LOG(UDA_LOG_DEBUG, "Waiting for Initial Client Block\n");

    int err = 0;
    constexpr const char* waiting_for_client_block = "waiting for the client block";

    if (!xdrrec_skiprecord(server_input)) {
        err = UDA_PROTOCOL_ERROR_5;
        UDA_LOG(UDA_LOG_DEBUG, "xdrrec_skiprecord error!\n");
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 5 Error (Client Block)");
        handshake_timed_out(uda::authentication::RefusalStage::ClientBlock, waiting_for_client_block, err, *client_block);
    } else {

        int protocol_id = UDA_PROTOCOL_CLIENT_BLOCK; // Recieve Client Block

        if ((err = protocol2(server_input, protocol_id, XDR_RECEIVE, nullptr, log_malloc_list, nullptr, client_block,
                             protocol_version, log_struct_list, 0, malloc_source)) != 0) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 10 Error (Client Block)");
            UDA_LOG(UDA_LOG_DEBUG, "protocol error! Client Block not received!\n");
            if (handshake_timed_out(uda::authentication::RefusalStage::ClientBlock, waiting_for_client_block, err,
                                    *client_block)) {
                return err;
            }
            if (!serverReceivedAnyBytes()) {
                // The client connected and hung up without sending anything: a TCP health
                // check, or a client that refused to send its token in cleartext (710). Nothing
                // was refused, so there is nothing for the audit log.
                UDA_LOG(UDA_LOG_DEBUG, "client closed the connection without sending a client block\n");
            } else {
                using namespace uda::authentication;
                auto rec = client_refusal(RefusalStage::ClientBlock, RefusalReason::ClientBlockMalformed, err,
                                          "CLIENT_BLOCK XDR decode failure (Protocol 10)", client_block->version);
                rec.decode_error = "Protocol 10 Error";
                record_refused_request(rec);
            }
        }

        if (err == 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Initial Client Block received\n");
            printClientBlock(*client_block);
        }

        // Test for an immediate CLOSEDOWN instruction

        if (client_block->timeout == 0 || client_block->clientFlags & CLIENTFLAG_CLOSEDOWN) {
            *server_closedown = 1;
            return err;
        }
    }

    if (err != 0)
        return err;

    int auth_err = 0; // non-zero: the client is refused with this code once it has been told why

#ifdef OIDCAUTHENTICATION
    // An empty value counts as unset, in both this branch and the non-OIDC one below.
    const char* auth_env = getenv("UDA_SERVER_AUTHENTICATION");
    if (auth_env != nullptr && auth_env[0] != '\0') {
        const auto gate = uda::server::check_oidc_client_auth(client_block, auth_env);
        if (gate.failed && uda::server::handshakeDeadlineExpired()) {
            return gate.error_code; // already recorded, and too late to tell the client
        }
        if (gate.failed) {
            UDA_ADD_ERROR(gate.error_code, gate.message.c_str());
            concatUdaError(&server_block->idamerrorstack);
            auth_err = gate.error_code;
        } else {
            auth_payload = gate.auth_payload;
            // The session lasts for the connection or the token, whichever is shorter.
            auth_session = uda::authentication::make_auth_session(auth_payload, gate.clock_skew_seconds);
            // The verified identity, in plain text: the one place the server records who a session belongs to
            // (the access log keeps the client-asserted name). `sub` is token content, so it is made printable.
            const std::string sub = uda::authentication::verified_sub(auth_payload);
            const std::string iss = auth_payload.contains("iss") && auth_payload["iss"].is_string()
                                        ? auth_payload["iss"].get<std::string>()
                                        : std::string();
            const long remaining = auth_session.seconds_remaining(std::time(nullptr));
            const std::string expires_in = remaining >= 0 ? std::to_string(remaining) + "s" : std::string("none");
            AUTH_LOG(UDA_LOG_INFO, "Auth: session authenticated provider=%s iss=%s sub=%s expires_in=%s\n",
                     gate.provider_name.c_str(), iss.empty() ? "-" : uda::authentication::for_log_line(iss).c_str(),
                     sub.empty() ? "-" : uda::authentication::for_log_line(sub).c_str(), expires_in.c_str());
        }
    }
#else
    // Built without OIDC support: if the operator asked for token authentication, refuse
    // rather than silently serving every client unauthenticated (fail closed, as
    // startupServer does for UDA_SERVER_TLS_MODE without SSLAUTHENTICATION).
    if (const char* auth_env = getenv("UDA_SERVER_AUTHENTICATION"); auth_env != nullptr && auth_env[0] != '\0') {
        // The detail is for the operator; the client is told only that the server is misconfigured.
        UDA_LOG(UDA_LOG_ERROR,
                "Authentication requested by UDA_SERVER_AUTHENTICATION=%s but this UDA server was built "
                "without OIDC support. Rebuild with ENABLE_OIDC_AUTH=ON or unset UDA_SERVER_AUTHENTICATION.\n",
                auth_env);
        auth_err = UDA_AUTH_ERR_CONFIG_INVALID;
        UDA_ADD_ERROR(auth_err, "Server authentication is misconfigured; contact the administrator");
        concatUdaError(&server_block->idamerrorstack);
    }
#endif

    // Send the server block (with any auth errors included so the client knows why)

    UDA_LOG(UDA_LOG_DEBUG, "Sending Initial Server Block \n");
    printServerBlock(*server_block);

    int protocol_id = UDA_PROTOCOL_SERVER_BLOCK;
    constexpr const char* sending_server_block = "sending the server block";

    if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, nullptr, server_block,
                         protocol_version, log_struct_list, 0, malloc_source)) != 0) {
        handshake_timed_out(uda::authentication::RefusalStage::ServerBlock, sending_server_block, err, *client_block);
        UDA_THROW_ERROR(err, "Protocol 11 Error (Server Block #1)");
    }

    if (!xdrrec_endofrecord(server_output, 1)) {
        handshake_timed_out(uda::authentication::RefusalStage::ServerBlock, sending_server_block, UDA_PROTOCOL_ERROR_7,
                            *client_block);
        UDA_THROW_ERROR(UDA_PROTOCOL_ERROR_7, "Protocol 7 Error (Server Block)");
    }

    UDA_LOG(UDA_LOG_DEBUG, "Initial Server Block sent without error\n");

    // Auth failure: signal server_closedown so the caller skips the request loop.
    // The client has already received the stable error code in the server block above.
    if (auth_err != 0) {
        *server_closedown = 1;
        return auth_err;
    }

    // The handshake is complete: from here on the idle limit applies. Not after a refusal, above: the server only closes
    // then, and with the socket still non-blocking the TLS shutdown cannot wait for the client.
    uda::server::endHandshakeDeadline();

    // If the protocol version is legacy (<=6), then divert full control to a legacy server

    if (client_block->version <= legacy_server_version) {
        UDA_LOG(UDA_LOG_DEBUG, "Diverting to the Legacy Server\n");
        UDA_LOG(UDA_LOG_DEBUG, "Client protocol %d\n", client_block->version);
        return legacyServer(*client_block, &pluginList, log_malloc_list, nullptr, &socket_list, protocol_version,
                            server_input, server_output, 0, malloc_source);
    }

    return err;
}

#ifdef USE_LANDLOCK
// Landlock builds enforce the policy from the environment by default (fail closed). Throws on failure.
static void enforce_landlock_from_environment()
{
    const auto policy = uda::server::landlock::policy_from_environment(true);
    if (policy.enabled) {
        uda::server::landlock::enforce_path_policy(policy);
        UDA_LOG(UDA_LOG_DEBUG, "Landlock filesystem policy enforced\n");
    } else {
        UDA_LOG(UDA_LOG_WARN, "Landlock disabled by UDA_LANDLOCK\n");
    }
}
#else
// Builds without Landlock only fail if the environment requests a policy, which they cannot enforce.
static void enforce_landlock_from_environment()
{
    if (uda::server::landlock::policy_from_environment(false).enabled) {
        throw std::runtime_error("Landlock policy requested but UDA was built without ENABLE_LANDLOCK=ON");
    }
    UDA_LOG(UDA_LOG_DEBUG, "Landlock disabled: UDA was built without ENABLE_LANDLOCK=ON\n");
}
#endif

// Applies the Landlock filesystem policy from the environment. Returns 0, or an error code if the policy is
// invalid, cannot be enforced, or is requested from a build without Landlock support.
int apply_landlock_policy(SERVER_BLOCK* server_block)
{
    try {
        enforce_landlock_from_environment();
    } catch (const std::exception& e) {
        // The XDR streams do not exist yet, so this error cannot be returned to the client, which only sees the
        // connection close. Also write to stderr (etc/server.log via udaserver.sh) because the default
        // UDA_LOG_LEVEL opens no log files. The policy is deliberately applied before SSL and plugin setup, so do
        // not defer it just to report the failure over the connection.
        fprintf(stderr, "UDA server: Landlock failed: %s\n", e.what());
        UDA_LOG(UDA_LOG_ERROR, "Landlock failed: %s\n", e.what());
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, 999, e.what());
        concatUdaError(&server_block->idamerrorstack);
        initUdaErrorStack();
        return 999;
    }
    return 0;
}

int startupServer(SERVER_BLOCK* server_block, ServerXdrStreams& streams, IoData* io_data, long long accepted_ms)
{
    static int socket_list_initialised = 0;
    static int plugin_list_initialised = 0;

    //-------------------------------------------------------------------------
    // Create the Server Log Directory: Fatal Error if any Problem Opening a Log?

    if (startup() != 0) {
        int err = FATAL_ERROR_LOGS;
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Fatal Error Opening the Server Logs");
        concatUdaError(&server_block->idamerrorstack);
        initUdaErrorStack();
        return err;
    }

    if (int err = apply_landlock_policy(server_block)) {
        return err;
    }

    UDA_LOG(UDA_LOG_DEBUG, "New Server Instance\n");

#if !defined(FATCLIENT)
    // Once per process, before any bytes (including the TLS handshake) are written.
    serverAdoptConnection();
    const int handshake_seconds = uda::common::env_config::handshake_timeout_seconds(
        [](const std::string& message) { UDA_LOG(UDA_LOG_WARN, "%s\n", message.c_str()); });
    uda::server::startHandshakeDeadline(serverSocket, accepted_ms, handshake_seconds);
#endif

    //-------------------------------------------------------------------------
    // Connect to the client with SSL (X509) authentication

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)

    // Create the SSL binding (on socket #0), the SSL context, and verify the client certificate
    // Identify the authenticated user for service authorisation

    putUdaServerSSLSocket(0);

    int err = 0;
    if ((err = startUdaServerSSL()) != 0) {
        return err;
    }

#else
    // Server was not compiled with SSL support.  Fail early if the operator has set TLS env vars —
    // without this check the client sends a TLS ClientHello, the server tries to parse it as an
    // XDR record mark (~369 MB length field), and both sides hang until timeout with no
    // intelligible error message.
    if (const std::string msg = serverTlsConfigError(); !msg.empty()) {
        // A misspelt mode would read as off and serve in the clear, so refuse it as a TLS build does.
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, UDA_TLS_ERR_CONFIG_INVALID, msg.c_str());
        UDA_LOG(UDA_LOG_ERROR, "%s\n", msg.c_str());
        return UDA_TLS_ERR_CONFIG_INVALID;
    }
    if (getServerTlsMode() != TlsMode::Off) {
        const char* var = tlsModeSourceVar("UDA_SERVER_TLS_MODE", "UDA_SERVER_SSL_AUTHENTICATE");
        const std::string msg = std::string("TLS requested by ") + var + "=" + std::getenv(var) +
                                " but this UDA server was built without SSLAUTHENTICATION. Rebuild with "
                                "SSLAUTHENTICATION enabled or set UDA_SERVER_TLS_MODE=off.";
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, UDA_TLS_ERR_CONFIG_INVALID, msg.c_str());
        UDA_LOG(UDA_LOG_ERROR, "%s\n", msg.c_str());
        return UDA_TLS_ERR_CONFIG_INVALID;
    }
#endif

    //-------------------------------------------------------------------------
    // Create the XDR Record Streams

    if (!streams.open(io_data)) {
        UDA_LOG(UDA_LOG_ERROR, "Unable to create XDR record streams\n");
#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
        closeUdaServerSSL();
#endif
        udaCloseLogging();
        return 999;
    }

    UDA_LOG(UDA_LOG_DEBUG, "XDR Streams Created\n");

    //-------------------------------------------------------------------------
    // Open and Initialise the Socket List (Once Only)

    if (!socket_list_initialised) {
        initSocketList(&socket_list);
        socket_list_initialised = 1;
    }

    //----------------------------------------------------------------------
    // Initialise the Data Reader Plugin list

    if (!plugin_list_initialised) {
        pluginList.count = 0;
        initPluginList(&pluginList, getServerEnvironment());
        plugin_list_initialised = 1;

        UDA_LOG(UDA_LOG_INFO, "List of Plugins available\n");
        for (int i = 0; i < pluginList.count; i++) {
            UDA_LOG(UDA_LOG_INFO, "[%d] %d %s\n", i, pluginList.plugin[i].request, pluginList.plugin[i].format);
        }
    }

    //----------------------------------------------------------------------------
    // Server Information: Operating System Name - may limit types of data that can be received by the Client

    char* env = nullptr;

    if ((env = getenv("OSTYPE")) != nullptr) {
        strcpy(server_block->OSName, env);
    } else if ((env = getenv("UDA_SERVER_OS")) != nullptr) {
        strcpy(server_block->OSName, env);
    }

    // Server Configuration and Environment DOI

    if ((env = getenv("UDA_SERVER_DOI")) != nullptr) {
        strcpy(server_block->DOI, env);
    }

    return 0;
}
