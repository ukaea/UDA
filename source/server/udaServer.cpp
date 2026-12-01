#include <fmt/format.h>
#include <cstdio>
#if defined(__GNUC__)
#  include <strings.h>
#else
#  define strncasecmp _strnicmp
#endif

#include <tuple>
#include <string>
#include <stdexcept>
#include <vector>

#include <client/udaClient.h>
#include <clientserver/initStructs.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/manageSockets.h>
#include <clientserver/printStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/udaErrors.h>
#include <clientserver/xdrlib.h>
#include <logging/accessLog.h>
#include <server/serverPlugin.h>
#include <structures/struct.h>
#include <cache/memcache.hpp>
#include <common/uuid.hpp>

#include "closeServerSockets.h"
#include "createXDRStream.h"
#include "getServerEnvironment.h"
#include "serverGetData.h"
#include "serverLegacyPlugin.h"
#include "serverProcessing.h"
#include "serverStartup.h"
#include "udaLegacyServer.h"
#include "initPluginList.h"
#include "landlock.h"

#ifdef SECURITYENABLED
#  include <security/serverAuthentication.h>
#endif

#if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
#  include <authentication/udaServerSSL.h>
#endif

//--------------------------------------------------------------------------------------
// static globals

constexpr int server_version = UDA_BATCH_PROTOCOL_VERSION;
static int protocol_version = server_version;
static int legacy_server_version = 6;
const static std::string server_uuid = uda::common::uuid::generate_random_uuid();

static USERDEFINEDTYPELIST* user_defined_type_list = nullptr;            // User Defined Structure Types from Data Files & Plugins
static LOGMALLOCLIST* log_malloc_list = nullptr;                        // List of all Heap Allocations for Data: Freed after data is dispatched
int malloc_source = UDA_MALLOC_SOURCE_NONE;

USERDEFINEDTYPELIST parsed_user_defined_type_list;              // Initial set of User Defined Structure Types

// Total amount sent for the last data request

static PLUGINLIST pluginList;                // List of all data reader plugins (internal and external shared libraries)
ENVIRONMENT environment;                // Holds local environment variable values

static SOCKETLIST socket_list;

typedef struct MetadataBlock {
    DATA_SOURCE data_source;
    SIGNAL signal_rec;
    SIGNAL_DESC signal_desc;
    SYSTEM_CONFIG system_config;
    DATA_SYSTEM data_system;
} METADATA_BLOCK;

struct BatchReply {
    bool extended = false;
    bool collect = false;
    int failed_index = -1;
    std::vector<METADATA_BLOCK> metadata;
};

static int startupServer(SERVER_BLOCK* server_block, XDR*& server_input, XDR*& server_output, IoData* io_data);
static int apply_landlock_policy(SERVER_BLOCK* server_block);

static int handleRequest(REQUEST_BLOCK* request_block, CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block,
                         BatchReply& reply,
                         DATA_BLOCK_LIST* data_block_list, int* fatal, int* server_closedown,
                         uda::cache::UdaCache* cache,
                         LOGSTRUCTLIST* log_struct_list, XDR* server_input, const unsigned int* total_datablock_size,
                         int* server_timeout);

static int doServerLoop(REQUEST_BLOCK* request_block, DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block,
                        SERVER_BLOCK* server_block, int* fatal, uda::cache::UdaCache* cache, LOGSTRUCTLIST* log_struct_list,
                        XDR* server_input, XDR* server_output, unsigned int* total_datablock_size,
                        int* server_tot_block_time, int* server_timeout);

static int sendMetadata(XDR* output, const METADATA_BLOCK& metadata, LOGSTRUCTLIST* log_struct_list,
                        unsigned int* total_datablock_size)
{
    // The XDR encoder accepts mutable pointers for both directions.
    const std::pair<int, const void*> records[] = {
        {UDA_PROTOCOL_DATA_SYSTEM, &metadata.data_system},
        {UDA_PROTOCOL_SYSTEM_CONFIG, &metadata.system_config},
        {UDA_PROTOCOL_DATA_SOURCE, &metadata.data_source},
        {UDA_PROTOCOL_SIGNAL, &metadata.signal_rec},
        {UDA_PROTOCOL_SIGNAL_DESC, &metadata.signal_desc},
    };
    for (const auto& record : records) {
        int err = protocol2(output, record.first, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                            const_cast<void*>(record.second), protocol_version, log_struct_list, 0, malloc_source);
        if (err != 0) {
            UDA_THROW_ERROR(err, "Error sending result metadata");
        }
    }
    *total_datablock_size += sizeof(METADATA_BLOCK);
    return 0;
}

static int
reportToClient(SERVER_BLOCK* server_block, DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block, int trap1Err,
               const BatchReply& reply, LOGSTRUCTLIST* log_struct_list, XDR* server_output,
               unsigned int* total_datablock_size);

static int doServerClosedown(CLIENT_BLOCK* client_block, REQUEST_BLOCK* request_block, DATA_BLOCK_LIST* data_block_list,
                             int server_tot_block_time, int server_timeout);

#ifdef SECURITYENABLED
static int authenticateClient(CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block);
#else
static int
handshakeClient(CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block, int* server_closedown,
                LOGSTRUCTLIST* log_struct_list, XDR* server_input, XDR* server_output);
#endif

//--------------------------------------------------------------------------------------
// Server Entry point

int udaServer(CLIENT_BLOCK client_block)
{
    int err = 0;

    REQUEST_BLOCK request_block;
    SERVER_BLOCK server_block;

    XDR* server_input = nullptr;
    XDR* server_output = nullptr;

    LOGSTRUCTLIST log_struct_list;
    initLogStructList(&log_struct_list);

    int server_tot_block_time = 0;
    int server_timeout = TIMEOUT;        // user specified Server Lifetime

    IoData io_data = {};
    io_data.server_tot_block_time = &server_tot_block_time;
    io_data.server_timeout = &server_timeout;

    //-------------------------------------------------------------------------
    // Initialise the Error Stack & the Server Status Structure
    // Reinitialised after each logging action

    initUdaErrorStack();
    initServerBlock(&server_block, server_version);
    snprintf(server_block.DOI, STRING_LENGTH, "%s", server_uuid.c_str());
    initRequestBlock(&request_block);

    uda::cache::UdaCache* cache = uda::cache::open_cache();

    static unsigned int total_datablock_size = 0;

    if ((err = startupServer(&server_block, server_input, server_output, &io_data)) != 0) return err;

#ifdef SECURITYENABLED
    err = authenticateClient(&client_block, &server_block);
#else
    int server_closedown = 0;
    err = handshakeClient(&client_block, &server_block, &server_closedown, &log_struct_list, server_input,
                          server_output);
#endif

    DATA_BLOCK_LIST data_block_list;
    data_block_list.count = 0;
    data_block_list.data = nullptr;

    if (!err && !server_closedown) {
        int fatal = 0;
        doServerLoop(&request_block, &data_block_list, &client_block, &server_block, &fatal, cache,
                     &log_struct_list, server_input, server_output,
                     &total_datablock_size, &server_tot_block_time, &server_timeout);
    }

    err = doServerClosedown(&client_block, &request_block, &data_block_list, server_tot_block_time, server_timeout);

    return err;
}

int
reportToClient(SERVER_BLOCK* server_block, DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block, int trap1Err,
               const BatchReply& reply, LOGSTRUCTLIST* log_struct_list, XDR* server_output,
               unsigned int* total_datablock_size)
{
    //----------------------------------------------------------------------------
    // Gather Server Error State

    // Every error-only reply must carry an error the client can recognise.
    if (trap1Err != 0 && udaNumErrors() == 0 && server_block->idamerrorstack.nerrors == 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, trap1Err, "Unable to complete data request");
    }
    concatUdaError(&server_block->idamerrorstack);
    closeUdaError();

    int err = 0;

    if (server_block->idamerrorstack.nerrors > 0) {
        server_block->error = server_block->idamerrorstack.idamerror[0].code;
        strcpy(server_block->msg, server_block->idamerrorstack.idamerror[0].msg);
    }

    //------------------------------------------------------------------------------------------------
    // How much data to be sent?

    *total_datablock_size = countDataBlockListSize(data_block_list, client_block);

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

    if (server_block->idamerrorstack.nerrors > 0) {
        err = server_block->idamerrorstack.idamerror[0].code;
    } else {
        err = trap1Err;
    }

    if (err != 0) {
        UDA_LOG(UDA_LOG_DEBUG, "Error Forces Exiting of Server Error Trap #2 Loop\n");

        if (reply.extended) {
            int index = reply.failed_index;
            if (!xdr_int(server_output, &index)) {
                return UDA_PROTOCOL_ERROR_7;
            }
        }

        // Send the error reply without a data list.

        if (!xdrrec_endofrecord(server_output, 1)) {
            err = UDA_PROTOCOL_ERROR_7;
            UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Server Data Block #2\n");
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 7 Error (Server Block)");
            return err;
        }

        return 0;
    }

    if (client_block->get_meta && !reply.extended) {
        METADATA_BLOCK empty{};
        const auto& metadata = reply.metadata.empty() ? empty : reply.metadata.back();
        if ((err = sendMetadata(server_output, metadata, log_struct_list, total_datablock_size)) != 0) {
            return err;
        }
    }

    //----------------------------------------------------------------------------
    // Send the Data

    printDataBlockList(*data_block_list);
    UDA_LOG(UDA_LOG_DEBUG, "Sending Data Block Structure to Client\n");

    if (protocol_version < 9) {
        for (int i = 0; i < data_block_list->count; ++i) {
            auto data_block = data_block_list->data[i];
            if (data_block.data_type == UDA_TYPE_CAPNP) {
                // client is too old to handle CAPNP data, just send back as blob.
                data_block.data_type = UDA_TYPE_UNSIGNED_CHAR;
            }
        }
    }

    if ((err = protocol2(server_output, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, nullptr, log_malloc_list,
                         user_defined_type_list, data_block_list, protocol_version, log_struct_list,
                         0, malloc_source)) != 0) {
        UDA_LOG(UDA_LOG_DEBUG, "Problem Sending Data Structure\n");
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 2 Error");
        return err;
    }

    if (reply.extended && client_block->get_meta) {
        // The metadata slot count is the data-block count. Error slots have no records.
        for (int i = 0; i < data_block_list->count; ++i) {
            bool_t present = data_block_list->data[i].errcode == 0;
            if (!xdr_bool(server_output, &present)) {
                UDA_THROW_ERROR(UDA_PROTOCOL_ERROR_8, "Error sending metadata presence");
            }
            if (present && (err = sendMetadata(server_output, reply.metadata[i], log_struct_list,
                                               total_datablock_size)) != 0) {
                return err;
            }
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

        if (data_block->data_type == UDA_TYPE_COMPOUND &&
            data_block->opaque_type != UDA_OPAQUE_TYPE_UNKNOWN) {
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
                                 data_block, protocol_version, log_struct_list, 0,
                                 malloc_source)) != 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Server Side Protocol Error (Opaque Structure Type)");
                return err;
            }

            UDA_LOG(UDA_LOG_DEBUG, "Hierarchical Data Structure sent to Client\n");
        }
    }

    return err;
}

#ifndef PROXYSERVER
static int redirectRequest(REQUEST_DATA* request, const CLIENT_BLOCK* client_block)
{
    std::string work;
    if (request->api_delim[0] != '\0') {
        work = fmt::format("UDA{}", request->api_delim);
    } else {
        work = fmt::format("UDA{}", environment.api_delim);
    }

    if (environment.server_proxy[0] != '\0' && strncasecmp(request->source, work.c_str(), work.size()) != 0) {

        // Check the Server Version is Compatible with the Originating client version ?

        if (client_block->version < 6) {
            UDA_THROW_ERROR(999,
                            "PROXY redirection: Originating Client Version not compatible with the PROXY server interface.");
        }

        // Test for Proxy calling itself indirectly => potential infinite loop
        // The UDA Plugin strips out the host and port data from the source so the originating server details are never passed.

        if (request->api_delim[0] != '\0') {
            work = fmt::format("UDA{}{}", request->api_delim, environment.server_this);
        } else {
            work = fmt::format("UDA{}{}", environment.api_delim, environment.server_this);
        }

        if (strstr(request->source, work.c_str()) != nullptr) {
            UDA_THROW_ERROR(999,
                            "PROXY redirection: The PROXY is calling itself - Recursive server calls are not advisable!");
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
    return 0;
}
#endif

static int checkResultType(DATA_BLOCK* data_block)
{
    if (protocol_version < 6 && data_block->data_type == UDA_TYPE_STRING) {
        data_block->data_type = UDA_TYPE_CHAR;
    }
    if (data_block->data_n > 0 &&
        (protocolVersionTypeTest(protocol_version, data_block->data_type) ||
         protocolVersionTypeTest(protocol_version, data_block->error_type))) {
        UDA_THROW_ERROR(UDA_PROTOCOL_ERROR_9999, "The data type requires a newer client library");
    }
    for (unsigned int i = 0; i < data_block->rank; ++i) {
        const DIMS& dim = data_block->dims[i];
        if (protocolVersionTypeTest(protocol_version, dim.data_type) ||
            protocolVersionTypeTest(protocol_version, dim.error_type)) {
            UDA_THROW_ERROR(UDA_PROTOCOL_ERROR_9999, "The coordinate type requires a newer client library");
        }
    }
    return 0;
}

static int fetchRequest(REQUEST_DATA* request, CLIENT_BLOCK client, DATA_BLOCK* data, bool batch,
                        METADATA_BLOCK& metadata, uda::cache::UdaCache* cache,
                        LOGSTRUCTLIST* log_struct_list, unsigned int private_flags)
{
    initDataSource(&metadata.data_source);
    initSignal(&metadata.signal_rec);
    initSignalDesc(&metadata.signal_desc);

    int err = 0;
#ifndef PROXYSERVER
    err = redirectRequest(request, &client);
#endif
    const char* error_message = "Unable to resolve request";
    if (err == 0) {
        if (protocol_version >= 6) {
            err = udaServerPlugin(request, &metadata.data_source, &metadata.signal_desc,
                                  &pluginList, getServerEnvironment());
        } else {
            err = udaServerLegacyPlugin(request, &metadata.data_source, &metadata.signal_desc);
        }
    }

    bool cache_hit = false;
    if (err == 0 && !client.get_meta) {
        auto* cached = cache_read(cache, request, log_malloc_list, user_defined_type_list, environment, 8,
                                  CLIENTFLAG_CACHE, log_struct_list, private_flags, malloc_source);
        if (cached != nullptr) {
            if (cached->errcode == 0) {
                *data = *cached;
                cache_hit = true;
            } else {
                freeDataBlock(cached);
            }
            free(cached);
        }
    }

    if (err == 0 && !cache_hit) {
        int depth = 0;
        ACTIONS actions_desc{};
        ACTIONS actions_sig{};
        initActions(&actions_desc);
        initActions(&actions_sig);
        error_message = "Unable to fetch requested data";
        err = udaGetData(&depth, request, client, data, &metadata.data_source, &metadata.signal_rec,
                         &metadata.signal_desc, &actions_desc, &actions_sig, &pluginList, log_malloc_list,
                         user_defined_type_list, &socket_list, protocol_version);
        freeActions(&actions_desc);
        freeActions(&actions_sig);
    }

    if (err == 0 && data->errcode != 0) {
        err = data->errcode;
        if (data->error_msg[0] != '\0') {
            error_message = data->error_msg;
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
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, error_message);
        }
        return err;
    }

    const int status = data->signal_status == DEFAULT_STATUS ? data->source_status : data->signal_status;
    if (batch && status == MIN_STATUS && !client.get_bad) {
        UDA_THROW_ERROR(DATA_STATUS_BAD, "Data status is bad");
    }
    const bool process = client.get_dimdble || client.get_timedble || client.get_scalar;
    if (process && serverProcessing(client, data) != 0) {
        UDA_THROW_ERROR(779, "Server-Side Processing Error");
    }
    if ((err = checkResultType(data)) != 0) {
        return err;
    }

    // Cache successful, unprocessed data so other clients can apply their own transformations.
    if (!cache_hit && !client.get_meta && !process) {
        cache_write(cache, request, data, log_malloc_list, user_defined_type_list, environment, 8,
                    CLIENTFLAG_CACHE, log_struct_list, private_flags, malloc_source);
        udaErrorLog(client, REQUEST_BLOCK{1, request}, nullptr);
        closeUdaError();
    }
    return 0;
}

int handleRequest(REQUEST_BLOCK* request_block, CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block,
                  BatchReply& reply,
                  DATA_BLOCK_LIST* data_block_list, int* fatal, int* server_closedown, uda::cache::UdaCache* cache,
                  LOGSTRUCTLIST* log_struct_list, XDR* server_input, const unsigned int* total_datablock_size,
                  int* server_timeout)
{
    UDA_LOG(UDA_LOG_DEBUG, "Start of Server Error Trap #1 Loop\n");

    //----------------------------------------------------------------------------
    // Client and Server States
    //
    // Errors: Fatal to Data Access
    //       Pass Back and Await Client Instruction

    int err = 0;

    initClientBlock(client_block, 0, "");

    UDA_LOG(UDA_LOG_DEBUG, "Waiting to receive Client Block\n");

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

    *server_timeout = client_block->timeout;         // User specified Server Lifetime
    unsigned int private_flags = client_block->privateFlags;      // Server to Server flags
    unsigned int clientFlags = client_block->clientFlags;        // Client set flags
    int altRank = client_block->altRank;                // Rank of Alternative source

    // Protocol Version: Lower of the client and server version numbers
    // This defines the set of elements within data structures passed between client and server
    // Must be the same on both sides of the socket

    protocol_version = server_version;
    if (client_block->version < server_version) {
        protocol_version = client_block->version;
    }

    reply.extended = protocol_version >= UDA_BATCH_PROTOCOL_VERSION && (clientFlags & CLIENTFLAG_BATCH_REPLY);
    reply.collect = reply.extended && (clientFlags & CLIENTFLAG_BATCH_COLLECT);

    // The client request may originate from a server.
    // Is the Originating server an externally facing server? If so then switch to this mode: preserve local access policy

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
        return err;                // Manage the Fatal Server State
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
                         user_defined_type_list, request_block, protocol_version, log_struct_list,
                         private_flags, malloc_source)) != 0) {
        *fatal = 1;
        UDA_THROW_ERROR(err, "Protocol 1 Error (Receiving Client Request)");
    }

    UDA_LOG(UDA_LOG_DEBUG, "Request Block Received\n");

    printClientBlock(*client_block);
    printServerBlock(*server_block);
    printRequestBlock(*request_block);

    if (request_block->num_requests > 0) {
        data_block_list->data = static_cast<DATA_BLOCK*>(calloc(request_block->num_requests, sizeof(DATA_BLOCK)));
        if (data_block_list->data == nullptr) {
            UDA_THROW_ERROR(ERROR_ALLOCATING_HEAP, "Unable to allocate result blocks");
        }
        data_block_list->count = request_block->num_requests;
        if (client_block->get_meta) {
            try {
                reply.metadata.resize(data_block_list->count);
            } catch (const std::bad_alloc&) {
                UDA_THROW_ERROR(ERROR_ALLOCATING_META_DATA_HEAP, "Unable to allocate result metadata");
            }
        }
        for (int i = 0; i < data_block_list->count; ++i) {
            initDataBlock(&data_block_list->data[i]);
        }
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

# ifdef PROXYSERVER

    // Name of the Proxy plugin

    char* proxyNameDefault = "UDA";
    char* proxyName = nullptr;

    char work[STRING_LENGTH];

    if ((proxyName = getenv("UDA_PROXYPLUGINNAME")) == nullptr) proxyName = proxyNameDefault;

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

        // Has a proxy host been specified in the server startup script? If not assume the plugin has a default host and port

        if (environment.server_proxy[0] == '\0') {
            if (request_block->api_delim[0] != '\0') {
                sprintf(work, "%s%s%s", proxyName, request_block->api_delim, request_block->source);
            } else {
                sprintf(work, "%s%s%s", proxyName, environment.api_delim, request_block->source);
            }

            strcpy(request_block->source, work);

        } else {                                                // UDA::host.port/source

            // Check the Server Version is Compatible with the Originating client version ?

            if (client_block->version < 6) {
                UDA_THROW_ERROR(999, "PROXY redirection: Originating Client Version not compatible with the PROXY server interface.");
            }

            // Test for Proxy calling itself indirectly => potential infinite loop
            // The UDA Plugin strips out the host and port data from the source so the originating server details are never passed.
            // Primitive test as the same IP address can be mapped to different names!
            // Should pass on the number of redirections and cap the limit!

            if (environment.server_this[0] != '\0') {
                if (request_block->api_delim[0] != '\0') {
                    sprintf(work, "%s%s%s", proxyName, request_block->api_delim, environment.server_this);
                } else {
                    sprintf(work, "%s%s%s", proxyName, environment.api_delim, environment.server_this);
                }

                if (strstr(request_block->source, work) != nullptr) {
                    UDA_THROW_ERROR(999, "PROXY redirection: The PROXY is calling itself - Recursive server calls are not advisable!");
                }
            }

            // Prepend the redirection UDA server details and replace the original

            if (request_block->source[0] == '/') {
                if (request_block->api_delim[0] != '\0')
                    sprintf(work, "%s%s%s%s", proxyName, request_block->api_delim, environment.server_proxy, request_block->source);
                else
                    sprintf(work, "%s%s%s%s", proxyName, environment.api_delim, environment.server_proxy, request_block->source);
            } else {
                if (request_block->api_delim[0] != '\0')
                    sprintf(work, "%s%s%s/%s", proxyName, request_block->api_delim, environment.server_proxy, request_block->source);
                else
                    sprintf(work, "%s%s%s/%s", proxyName, environment.api_delim, environment.server_proxy, request_block->source);
            }
            strcpy(request_block->source, work);
        }

        UDA_LOG(UDA_LOG_DEBUG, "PROXY Redirection to %s avoiding %s\n", environment.server_proxy, environment.server_this);
        UDA_LOG(UDA_LOG_DEBUG, "plugin: %s\n", proxyName);
        UDA_LOG(UDA_LOG_DEBUG, "source: %s\n", request_block->source);
    }

# endif

    //----------------------------------------------------------------------
    // Write to the Access Log

    udaAccessLog(TRUE, *client_block, *request_block, *server_block,
                 *total_datablock_size);

    //----------------------------------------------------------------------------------------------
    // If this is a PUT request then receive the putData structure

    for (int i = 0; i < request_block->num_requests; ++i) {
        REQUEST_DATA* request = &request_block->requests[i];

        initPutDataBlockList(&request->putDataBlockList);

        if (request->put) {
            if ((err = protocol2(server_input, UDA_PROTOCOL_PUTDATA_BLOCK_LIST, XDR_RECEIVE, nullptr, log_malloc_list,
                                 user_defined_type_list, &request->putDataBlockList, protocol_version,
                                 log_struct_list, private_flags, malloc_source)) != 0) {
                UDA_THROW_ERROR(err, "Protocol 1 Error (Receiving Client putDataBlockList)");
            }

            UDA_LOG(UDA_LOG_DEBUG, "putData Block List Received\n");
            UDA_LOG(UDA_LOG_DEBUG, "Number of PutData Blocks: %d\n", request->putDataBlockList.blockCount);
        }
    }

    // Flush (mark as at EOF) the input socket buffer: no more data should be read from this point

    xdrrec_eof(server_input);

    UDA_LOG(UDA_LOG_DEBUG, "****** Incoming tcp packet received without error. Accessing data.\n");

    const bool batch = reply.extended || request_block->num_requests > 1;
    for (int i = 0; i < request_block->num_requests; ++i) {
        auto* request = &request_block->requests[i];
        auto* data_block = &data_block_list->data[i];
        METADATA_BLOCK scratch{};
        auto& metadata = client_block->get_meta ? reply.metadata[i] : scratch;

        err = fetchRequest(request, *client_block, data_block, batch, metadata, cache, log_struct_list, private_flags);
        if (err == 0) {
            continue;
        }

        if (!reply.collect) {
            reply.failed_index = i;
            return err;
        }

        UDA_ERROR_STACK errors;
        errors.nerrors = 0;
        concatUdaError(&errors);
        REQUEST_BLOCK failed_request{};
        failed_request.num_requests = 1;
        failed_request.requests = request;
        udaErrorLog(*client_block, failed_request, &errors);
        closeUdaError();

        freeDataBlock(data_block);
        initDataBlock(data_block);
        data_block->errcode = err;
        strcpy(data_block->error_msg, errors.nerrors ? errors.idamerror[0].msg : "Unable to complete data request");
    }

    return 0;
}

int doServerLoop(REQUEST_BLOCK* request_block, DATA_BLOCK_LIST* data_block_list, CLIENT_BLOCK* client_block,
                 SERVER_BLOCK* server_block, int* fatal, uda::cache::UdaCache* cache, LOGSTRUCTLIST* log_struct_list,
                 XDR* server_input, XDR* server_output, unsigned int* total_datablock_size, int* server_tot_block_time,
                 int* server_timeout)
{
    int err = 0;

    int next_protocol;

    do {
        UDA_LOG(UDA_LOG_DEBUG, "Start of Server Wait Loop\n");

        // Create a new userdefinedtypelist for the request by copying the parseduserdefinedtypelist structure
        //copyUserDefinedTypeList(&userdefinedtypelist);

        getInitialUserDefinedTypeList(&user_defined_type_list);
        parsed_user_defined_type_list = *user_defined_type_list;
        printUserDefinedTypeList(*user_defined_type_list);

        log_malloc_list = (LOGMALLOCLIST*)malloc(sizeof(LOGMALLOCLIST));
        initLogMallocList(log_malloc_list);

        int server_closedown = 0;
        BatchReply reply;
        err = handleRequest(request_block, client_block, server_block, reply, data_block_list, fatal,
                            &server_closedown, cache, log_struct_list, server_input, total_datablock_size, server_timeout);

        // Reset server block time to zero so that we only kill the server after TIMEOUT minutes of inactivity
        *server_tot_block_time = 0;

        if (server_closedown) {
            break;
        }

        UDA_LOG(UDA_LOG_DEBUG, "Handle Request Error: %d [%d]\n", err, *fatal);

        err = reportToClient(server_block, data_block_list, client_block, err, reply,
                             log_struct_list, server_output, total_datablock_size);
        if (err != 0) {
            *fatal = 1;
        }

        UDA_LOG(UDA_LOG_DEBUG, "Data structures sent to client\n");
        UDA_LOG(UDA_LOG_DEBUG, "Report To Client Error: %d [%d]\n", err, *fatal);

        udaAccessLog(FALSE, *client_block, *request_block, *server_block,
                     *total_datablock_size);

        err = 0;
        next_protocol = UDA_PROTOCOL_SLEEP;
        UDA_LOG(UDA_LOG_DEBUG, "Next Protocol %d Received\n", next_protocol);

        //----------------------------------------------------------------------------
        // Free Data Block Heap Memory

        UDA_LOG(UDA_LOG_DEBUG, "freeUserDefinedTypeList\n");
        freeUserDefinedTypeList(user_defined_type_list);
        user_defined_type_list = nullptr;

        freeMallocLogList(log_malloc_list);
        free(log_malloc_list);
        log_malloc_list = nullptr;

        UDA_LOG(UDA_LOG_DEBUG, "freeDataBlockList\n");
        freeDataBlockList(data_block_list);

        //----------------------------------------------------------------------------
        // Write the Error Log Record & Free Error Stack Heap

        UDA_LOG(UDA_LOG_DEBUG, "concatUdaError\n");
        concatUdaError(&server_block->idamerrorstack);        // Update Server State with Error Stack

        UDA_LOG(UDA_LOG_DEBUG, "closeUdaError\n");
        closeUdaError();

        UDA_LOG(UDA_LOG_DEBUG, "udaErrorLog\n");
        udaErrorLog(*client_block, *request_block, &server_block->idamerrorstack);
        freeRequestBlock(request_block);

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

    udaServerRedirectStdStreams(false, true);

    UDA_LOG(UDA_LOG_DEBUG, "Server Shutting Down\n");
    if (server_tot_block_time > 1000 * server_timeout) {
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
    // Free Structure Definition List (don't free the structure as stack variable)

    //freeUserDefinedTypeList(&parseduserdefinedtypelist);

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
    static int authenticationNeeded = 1;            // No data access until this is set TRUE

    initClientBlock(client_block, 0, "");

    if (authenticationNeeded && protocolVersion >= UDA_SECURITY_VERSION) {
        // User or intermediate server Must Authenticate
        // If the request is passed on through a chain of servers, user#2 authentication occurs within the external server.
        // An authentication structure is passed back from the server to the client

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
        // Decrypt token B with the server private key                => Proof Client has valid private key == client authenticated
        // Test token B identical to that sent in step 4
        // Generate a new token B and encrypt with the client public key    => maintain mutual authentication
        // Send the server_block

        if ((err = serverAuthentication(client_block, server_block, SERVER_VERIFY_TOKEN)) != 0) {
            UDA_THROW_ERROR(err, "Client or Server Authentication Failed #7");
        }

        authenticationNeeded = 0;
    }

    return 0;
}
#endif

int handshakeClient(CLIENT_BLOCK* client_block, SERVER_BLOCK* server_block, int* server_closedown,
                    LOGSTRUCTLIST* log_struct_list, XDR* server_input, XDR* server_output)
{
    // Exchange version details - once only

    initClientBlock(client_block, 0, "");

    // Receive the client block, respecting earlier protocol versions

    UDA_LOG(UDA_LOG_DEBUG, "Waiting for Initial Client Block\n");

    int err = 0;

    if (!xdrrec_skiprecord(server_input)) {
        err = UDA_PROTOCOL_ERROR_5;
        UDA_LOG(UDA_LOG_DEBUG, "xdrrec_skiprecord error!\n");
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 5 Error (Client Block)");
    } else {

        int protocol_id = UDA_PROTOCOL_CLIENT_BLOCK;        // Recieve Client Block

        if ((err = protocol2(server_input, protocol_id, XDR_RECEIVE, nullptr, log_malloc_list, user_defined_type_list,
                             client_block, protocol_version, log_struct_list, 0,
                             malloc_source)) != 0) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 10 Error (Client Block)");
            UDA_LOG(UDA_LOG_DEBUG, "protocol error! Client Block not received!\n");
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

    if (err != 0) return err;

    // Flush (mark as at EOF) the input socket buffer (not all client state data may have been read - version dependent)

    // Protocol Version: Lower of the client and server version numbers
    // This defines the set of elements within data structures passed between client and server
    // Must be the same on both sides of the socket
    // set in xdr_client

    //protocolVersion = serverVersion;
    //if(client_block.version < serverVersion) protocolVersion = client_block.version;
    //if(client_block.version < server_block.version) protocolVersion = client_block.version;

    // Send the server block

    UDA_LOG(UDA_LOG_DEBUG, "Sending Initial Server Block \n");
    printServerBlock(*server_block);

    int protocol_id = UDA_PROTOCOL_SERVER_BLOCK;        // Receive Server Block: Server Aknowledgement

    if ((err = protocol2(server_output, protocol_id, XDR_SEND, nullptr, log_malloc_list, user_defined_type_list,
                         server_block, protocol_version, log_struct_list, 0, malloc_source)) != 0) {
        UDA_THROW_ERROR(err, "Protocol 11 Error (Server Block #1)");
    }

    if (!xdrrec_endofrecord(server_output, 1)) {    // Send data now
        UDA_THROW_ERROR(UDA_PROTOCOL_ERROR_7, "Protocol 7 Error (Server Block)");
    }

    UDA_LOG(UDA_LOG_DEBUG, "Initial Server Block sent without error\n");

    // If the protocol version is legacy (<=6), then divert full control to a legacy server

    if (client_block->version <= legacy_server_version) {
        UDA_LOG(UDA_LOG_DEBUG, "Diverting to the Legacy Server\n");
        UDA_LOG(UDA_LOG_DEBUG, "Client protocol %d\n", client_block->version);
        return legacyServer(*client_block, &pluginList, log_malloc_list, user_defined_type_list, &socket_list,
                            protocol_version, server_input, server_output, 0, malloc_source);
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

int startupServer(SERVER_BLOCK* server_block, XDR*& server_input, XDR*& server_output, IoData* io_data)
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

#endif

    //-------------------------------------------------------------------------
    // Create the XDR Record Streams

    std::tie(server_input, server_output) = serverCreateXDRStream(io_data);

    UDA_LOG(UDA_LOG_DEBUG, "XDR Streams Created\n");

    //-------------------------------------------------------------------------
    // Open and Initialise the Socket List (Once Only)

    if (!socket_list_initialised) {
        initSocketList(&socket_list);
        socket_list_initialised = 1;
    }

    //----------------------------------------------------------------------
    // Initialise General Structure Passing

    // this step needs doing once only - the first time a generalised user defined structure is encountered.
    // For FAT clients use a static state variable to prevent multiple parsing

/*
    if (!fileParsed) {
        fileParsed = 1;
        initUserDefinedTypeList(&parseduserdefinedtypelist);

        char* token = nullptr;
        if ((token = getenv("UDA_SARRAY_CONFIG")) == nullptr) {
            UDA_THROW_ERROR(999, "No Environment variable UDA_SARRAY_CONFIG");
        }

        UDA_LOG(UDA_LOG_DEBUG, "Parsing structure definition file: %s\n", token);
        parseIncludeFile(&parseduserdefinedtypelist, token); // file containing the SARRAY structure definition
        printUserDefinedTypeList(parseduserdefinedtypelist);
    }
*/

    user_defined_type_list = nullptr;                                     // Startup State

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
