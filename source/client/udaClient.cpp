#include "udaClient.h"
#ifndef FATCLIENT
#  include "detail/batchReply.h"
#endif

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>
#include <tuple>

#include <logging/logging.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaDefines.h>
#include <clientserver/errorLog.h>
#include <clientserver/errorLogInternal.h>
#include <clientserver/initStructs.h>
#include <clientserver/nativeLong.h>
#include <clientserver/userid.h>
#include <clientserver/printStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/udaTypes.h>
#include <structures/struct.h>
#include <client/cancelInternal.h>
#include <client/connection.h>
#include <client/getEnvironment.h>
#include <cache/fileCache.h>
#include <cache/memcache.hpp>

#include "closedown.h"
#include "accAPI.h"

#ifdef FATCLIENT
#  include <clientserver/compressDimInternal.h>
#  include <server/udaServer.h>
#else
#  include "clientXDRStream.h"
#  include <clientserver/xdrlib.h>
#  include <cache/memcache.hpp>
#  include <cache/fileCache.h>
#  include <cassert>
#  ifdef SSLAUTHENTICATION
#    include <authentication/udaClientSSL.h>
#  endif
#endif

#include <authentication/auth_log.h>
#include <authentication/tls_mode.h>
#include <common/uda_env_options.hpp>

//------------------------------------------------ Static Globals ------------------------------------------------------

int client_version = UDA_PROTOCOL_VERSION;

//----------------------------------------------------------------------------------------------------------------------
// FATCLIENT objects shared with server code

#ifndef FATCLIENT
USERDEFINEDTYPELIST* g_user_defined_type_list = nullptr;            // List of all known User Defined Structure Types
LOGMALLOCLIST* g_log_malloc_list = nullptr;                         // List of all Heap Allocations for Data
unsigned int g_last_malloc_index = 0;                               // Malloc Log search index last value
unsigned int* g_last_malloc_index_value = &g_last_malloc_index;;    // Preserve Malloc Log search index last value in GENERAL_STRUCT
XDR** g_client_input = nullptr;
XDR** g_client_output = nullptr;
LOGSTRUCTLIST* g_log_struct_list = nullptr;
#endif // FATCLIENT

//----------------------------------------------------------------------------------------------------------------------

CLIENT_BLOCK client_block;
thread_local SERVER_BLOCK server_block;

// Storage for the bearer token that client_block.authenticationBlock.payload points at.
// client_block is copied by value into and out of per-thread state (udaLockThread /
// udaUnlockThread), so the payload must not be heap memory that client_block owns and
// frees: one thread would free a buffer another thread's saved copy still points to.
// The token comes from the process environment, so one copy serves every thread; the
// payload pointer is re-aimed at it before each send.
static std::string g_auth_token;

time_t tv_server_start = 0;
time_t tv_server_end = 0;

char client_username[STRING_LENGTH] = "client";

int authentication_needed = 1; // Enable the mutual authentication conversation at startup

#ifndef FATCLIENT

void setUserDefinedTypeList(USERDEFINEDTYPELIST* userdefinedtypelist_in)
{
    g_user_defined_type_list = userdefinedtypelist_in;
}

void setLogMallocList(LOGMALLOCLIST* logmalloclist_in)
{
    g_log_malloc_list = logmalloclist_in;
}

#else
extern SOCKETLIST socket_list;
#endif

#ifndef FATCLIENT
// The bearer token goes to the server in the handshake, the first CLIENT_BLOCK of a connection, and nowhere else. The
// server verifies it there; every later CLIENT_BLOCK has CLIENTFLAG_AUTHENTICATE cleared, so the token crosses the
// network once per connection, and a new connection (age timeout, cancel, a dead server, a switch of endpoint) is a new
// handshake that attaches whatever UDA_AUTH_TOKEN is then. Returns 0 when the block is attached or there is no token,
// otherwise an error code, with the error pushed.
static int attachHandshakeToken(CLIENT_BLOCK* client_block)
{
    const char* token = getenv("UDA_AUTH_TOKEN");
    if (token == nullptr || token[0] == '\0') { // an empty value counts as unset
        AUTH_LOG(UDA_LOG_DEBUG, "Auth: UDA_AUTH_TOKEN not set, no bearer token will be sent\n");
        return 0;
    }
    AUTH_LOG(UDA_LOG_DEBUG, "Auth: UDA_AUTH_TOKEN is set\n");

    // The protocol caps the token size. Without this check an oversized token fails
    // inside XDR encoding as an unexplained "Protocol 10 Error".
    if (strlen(token) > UDA_MAX_AUTH_PAYLOAD_LENGTH) {
        char msg[256];
        snprintf(msg, sizeof(msg),
                 "UDA_AUTH_TOKEN is %zu bytes, larger than the %u-byte maximum the UDA protocol "
                 "carries; request a smaller token (fewer groups or roles in its claims)",
                 strlen(token), UDA_MAX_AUTH_PAYLOAD_LENGTH);
        AUTH_LOG(UDA_LOG_ERROR, "Auth: %s\n", msg);
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, UDA_AUTH_ERR_TOKEN_INVALID, msg);
        return UDA_AUTH_ERR_TOKEN_INVALID;
    }

    // A bearer token on an unencrypted connection is readable by anything on the
    // path, and replayable by anyone who reads it, so it is not sent. Local
    // development against a plain-TCP server opts in with
    // UDA_ALLOW_TOKEN_WITHOUT_TLS=1. Judge by the mode TLS setup actually resolved
    // (an SSL:// host means mutual TLS even with UDA_CLIENT_TLS_MODE unset), not by
    // the environment alone.
#  if defined(SSLAUTHENTICATION)
    const bool cleartext = getUdaClientSSLDisabled();
#  else
    const bool cleartext = true;
#  endif
    if (cleartext) {
        if (!uda::common::env_config::evaluate_bool_param("UDA_ALLOW_TOKEN_WITHOUT_TLS", false)) {
            const char* msg = "UDA_AUTH_TOKEN is set but the connection is not encrypted (TLS mode off); "
                              "the token was not sent. Set UDA_CLIENT_TLS_MODE=server or mutual, or set "
                              "UDA_ALLOW_TOKEN_WITHOUT_TLS=1 for local development only";
            AUTH_LOG(UDA_LOG_ERROR, "Auth: %s\n", msg);
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, UDA_TLS_ERR_CONFIG_INVALID, msg);
            return UDA_TLS_ERR_CONFIG_INVALID;
        }
        AUTH_LOG(UDA_LOG_WARN,
                 "Auth: sending a bearer token over an unencrypted connection because "
                 "UDA_ALLOW_TOKEN_WITHOUT_TLS is set — do not use this in production\n");
    }

    client_block->clientFlags |= CLIENTFLAG_AUTHENTICATE;
    client_block->authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
    g_auth_token = token;
    // XDR only reads the payload when sending, so a non-owning pointer is enough.
    client_block->authenticationBlock.payload =
        reinterpret_cast<unsigned char*>(const_cast<char*>(g_auth_token.c_str()));
    client_block->authenticationBlock.payload_length = static_cast<unsigned int>(g_auth_token.size());
    AUTH_LOG(UDA_LOG_DEBUG, "Auth: attached authentication block type=bearer payload_length=%u\n",
             client_block->authenticationBlock.payload_length);
    return 0;
}

// Called straight after the handshake is sent, whether or not it succeeded: no later message carries the token.
static void detachToken(CLIENT_BLOCK* client_block)
{
    client_block->clientFlags &= ~static_cast<unsigned int>(CLIENTFLAG_AUTHENTICATE);
    client_block->authenticationBlock = AUTHENTICATION_BLOCK{};
    g_auth_token.clear();
}
#endif // FATCLIENT

// With a bearer token set, the client does not use its caches. A cache is keyed by request, not by identity, so data
// one identity was allowed to read would be served from disk to the next process that asks, token or no token. The
// property flags are left as the user set them (getters still report them); only the use of the caches is switched off.
#ifndef FATCLIENT
static bool clientCacheAllowed()
{
    const char* token = getenv("UDA_AUTH_TOKEN");
    if (token == nullptr || token[0] == '\0') {
        return true;
    }
    static bool announced = false;
    if (!announced) {
        announced = true;
        UDA_LOG(UDA_LOG_INFO, "client cache disabled because UDA_AUTH_TOKEN is set\n");
    }
    return false;
}
#endif

void updateClientBlock(CLIENT_BLOCK* str, const CLIENT_FLAGS* client_flags, unsigned int private_flags)
{
    // other structure elements are set when the structure is initialised

    // ****** LEGACY ******

    str->timeout = client_flags->user_timeout;
    // Never the token flag: only the handshake carries a token (see attachHandshakeToken)
    str->clientFlags = client_flags->flags & ~static_cast<unsigned int>(CLIENTFLAG_AUTHENTICATE);
    str->altRank = client_flags->alt_rank;
    str->compressDim = client_flags->no_dim_compression ? 0 : COMPRESS_DIM;
    str->get_datadble = client_flags->get_datadble;
    str->get_dimdble = client_flags->get_dimdble;
    str->get_timedble = client_flags->get_timedble;
    str->get_scalar = client_flags->get_scalar;
    str->get_bytes = client_flags->get_bytes;
    str->get_bad = client_flags->get_bad;
    str->get_meta = client_flags->get_meta;
    str->get_asis = client_flags->get_asis;
    str->get_uncal = client_flags->get_uncal;
    str->get_notoff = client_flags->get_notoff;
    str->get_nodimdata = client_flags->get_nodimdata;
    str->privateFlags = private_flags;
}
#  ifndef NOLIBMEMCACHED
/**
 * Check the local cache for the data (GET methods only - Note: some GET methods may disguise PUT methods!)
 *
 * @param request_data
 * @param p_data_block
 * @return
 */
int check_file_cache(const REQUEST_DATA* request_data, DATA_BLOCK** p_data_block, LOGMALLOCLIST* log_malloc_list,
                     USERDEFINEDTYPELIST* user_defined_type_list, LOGSTRUCTLIST* log_struct_list,
                     CLIENT_FLAGS* client_flags, unsigned int private_flags, int malloc_source, int proto_version)
{
    if (client_flags->flags & CLIENTFLAG_FILECACHE && !request_data->put) {
        // Query the cache for the Data
        DATA_BLOCK* data = udaFileCacheRead(request_data, log_malloc_list, user_defined_type_list, proto_version,
                                            log_struct_list, private_flags, malloc_source);

        if (data != nullptr) {
            // Success
            int data_block_idx = udaGetNewDataHandle();

            if (data_block_idx < 0) {            // Error
                return -data_block_idx;
            }

            *p_data_block = getIdamDataBlock(data_block_idx);

            memcpy(*p_data_block, data, sizeof(DATA_BLOCK));
            free(data);

            return data_block_idx;
        }
    }

    return -1;
}

int check_mem_cache(uda::cache::UdaCache* cache, REQUEST_DATA* request_data, DATA_BLOCK** p_data_block,
                    LOGMALLOCLIST* log_malloc_list, USERDEFINEDTYPELIST* user_defined_type_list,
                    LOGSTRUCTLIST* log_struct_list, CLIENT_FLAGS* client_flags, unsigned int private_flags,
                    int malloc_source, int proto_version)
{
    // Check Client Properties for permission to cache
    if ((client_flags->flags & CLIENTFLAG_CACHE) && !request_data->put) {

        // Open the Cache
        if (cache == nullptr) {
            cache = uda::cache::open_cache();
        }

        // Query the cache for the Data
        DATA_BLOCK* data = cache_read(cache, request_data, log_malloc_list, user_defined_type_list,
                                      *getIdamClientEnvironment(), proto_version, client_flags->flags,
                                      log_struct_list, private_flags, malloc_source);

        if (data != nullptr) {
            // Success
            int data_block_idx = udaGetNewDataHandle();

            if (data_block_idx < 0) {            // Error
                return -data_block_idx;
            }

            *p_data_block = getIdamDataBlock(data_block_idx);

            memcpy(*p_data_block, data, sizeof(DATA_BLOCK));
            free(data);

            return data_block_idx;
        }
    }

    return -1;
}
#endif
void copyDataBlock(DATA_BLOCK* str, DATA_BLOCK* in)
{
    *str = *in;
    memcpy(str->errparams, in->errparams, MAXERRPARAMS);
    memcpy(str->data_units, in->data_units, STRING_LENGTH);
    memcpy(str->data_label, in->data_label, STRING_LENGTH);
    memcpy(str->data_desc, in->data_desc, STRING_LENGTH);
    memcpy(str->error_msg, in->error_msg, STRING_LENGTH);
    initClientBlock(&str->client_block, 0, "");
}

void copyClientBlock(CLIENT_BLOCK* str, const CLIENT_FLAGS* client_flags)
{
    // other structure elements are set when the structure is initialised

    // ****** LEGACY ******

    str->timeout = client_flags->user_timeout;
    str->clientFlags = client_flags->flags;
    str->altRank = client_flags->alt_rank;
    str->compressDim = client_flags->no_dim_compression ? 0 : COMPRESS_DIM;
    str->get_datadble = client_flags->get_datadble;
    str->get_dimdble = client_flags->get_dimdble;
    str->get_timedble = client_flags->get_timedble;
    str->get_scalar = client_flags->get_scalar;
    str->get_bytes = client_flags->get_bytes;
    str->get_bad = client_flags->get_bad;
    str->get_meta = client_flags->get_meta;
    str->get_asis = client_flags->get_asis;
    str->get_uncal = client_flags->get_uncal;
    str->get_notoff = client_flags->get_notoff;
    str->get_nodimdata = client_flags->get_nodimdata;
}

/*
      *** stop using Data_Block_Count-1 to identify the new DATA_BLOCK structure, use newHandleIndex
      *** retain Data_Block_Count as this identifies the upper value of valid handles issued
      *** search for a handle < 0
      *** when freed/initialised, the DATA_BLOCK handle should be set to -1
      *** are there any instances where the data_block handle value is used?
*/

#ifndef FATCLIENT
// Whether the first error recorded since the stack held `mark` of them is that a structure was refused on macOS
// (structures/untransferredFields.h)
static bool isStructureRefused(int mark)
{
    auto errors = std::make_unique<UDA_ERROR_STACK>();
    errors->nerrors = 0;
    concatUdaError(errors.get());
    return mark >= 0 && static_cast<unsigned int>(mark) < errors->nerrors &&
           errors->idamerror[mark].code == UDA_STRUCTURE_ERR_REFUSED;
}

/*
 * Fetch Hierarchical Data Structures
 *
 * manages it's own client/server conversation current buffer status in protocolXML2 ...
 */
static int
fetchHierarchicalData(XDR* client_input, DATA_BLOCK* data_block, LOGSTRUCTLIST* log_struct_list,
                      unsigned int private_flags, int malloc_source, int proto_version)
{
    if (data_block->data_type == UDA_TYPE_COMPOUND &&
        data_block->opaque_type != UDA_OPAQUE_TYPE_UNKNOWN) {

        int protocol_id;
        if (data_block->opaque_type == UDA_OPAQUE_TYPE_XML_DOCUMENT) {
            protocol_id = UDA_PROTOCOL_META;
        } else if (data_block->opaque_type == UDA_OPAQUE_TYPE_STRUCTURES ||
                   data_block->opaque_type == UDA_OPAQUE_TYPE_XDRFILE ||
                   data_block->opaque_type == UDA_OPAQUE_TYPE_XDROBJECT) {
            protocol_id = UDA_PROTOCOL_STRUCTURES;
        } else {
            protocol_id = UDA_PROTOCOL_EFIT;
        }

        UDA_LOG(UDA_LOG_DEBUG, "Receiving Hierarchical Data Structure from Server\n");

        int err = 0;
        const int errors_before = udaNumErrors();
        if ((err = protocol2(client_input, protocol_id, XDR_RECEIVE, nullptr, g_log_malloc_list, g_user_defined_type_list,
                             data_block, proto_version, log_struct_list, private_flags, malloc_source)) != 0) {
            if (isStructureRefused(errors_before)) {
                err = UDA_STRUCTURE_ERR_REFUSED;    // rather than the code of any failure to receive
            }
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Client Side Protocol Error (Opaque Structure Type)");
            return err;
        }
    } else if (data_block->opaque_type == UDA_OPAQUE_TYPE_STRUCTURES) {
        // No structures follow data of another type (a server sends them for compound data only)
        data_block->opaque_type = UDA_OPAQUE_TYPE_UNKNOWN;
        data_block->opaque_count = 0;
    }

    return 0;
}
#endif

#ifndef FATCLIENT
static void freeMeta(DATA_BLOCK& block)
{
    free(block.data_system);
    free(block.system_config);
    free(block.data_source);
    free(block.signal_rec);
    free(block.signal_desc);
    block.data_system = nullptr;
    block.system_config = nullptr;
    block.data_source = nullptr;
    block.signal_rec = nullptr;
    block.signal_desc = nullptr;
}
#endif

static int allocMeta(DATA_SYSTEM** data_system, SYSTEM_CONFIG** system_config, DATA_SOURCE** data_source,
                     SIGNAL** signal_rec, SIGNAL_DESC** signal_desc)
{
    int err = 0;

    // Allocate memory for the Meta Data
    *data_system = (DATA_SYSTEM*)malloc(sizeof(DATA_SYSTEM));
    *system_config = (SYSTEM_CONFIG*)malloc(sizeof(SYSTEM_CONFIG));
    *data_source = (DATA_SOURCE*)malloc(sizeof(DATA_SOURCE));
    *signal_rec = (SIGNAL*)malloc(sizeof(SIGNAL));
    *signal_desc = (SIGNAL_DESC*)malloc(sizeof(SIGNAL_DESC));

    if (*data_system == nullptr || *system_config == nullptr || *data_source == nullptr ||
            *signal_rec == nullptr || *signal_desc == nullptr) {
        err = ERROR_ALLOCATING_META_DATA_HEAP;
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Error Allocating Heap for Meta Data");
        return err;
    }

    return err;
}

static int
fetchMeta(XDR* client_input, DATA_SYSTEM* data_system, SYSTEM_CONFIG* system_config, DATA_SOURCE* data_source,
          SIGNAL* signal_rec, SIGNAL_DESC* signal_desc, LOGSTRUCTLIST* log_struct_list, unsigned int private_flags,
          int malloc_source, int proto_version)
{
    int err = 0;

#ifndef FATCLIENT   // <========================== Client Server Code Only
    if ((err = protocol2(client_input, UDA_PROTOCOL_DATA_SYSTEM, XDR_RECEIVE, nullptr, g_log_malloc_list, g_user_defined_type_list,
                         data_system, proto_version, log_struct_list, private_flags, malloc_source)) != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 4 Error (Data System)");
        return err;
    }
    printDataSystem(*data_system);

    if ((err = protocol2(client_input, UDA_PROTOCOL_SYSTEM_CONFIG, XDR_RECEIVE, nullptr, g_log_malloc_list, g_user_defined_type_list,
                         system_config, proto_version, log_struct_list, private_flags, malloc_source)) != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 5 Error (System Config)");
        return err;
    }
    printSystemConfig(*system_config);

    if ((err = protocol2(client_input, UDA_PROTOCOL_DATA_SOURCE, XDR_RECEIVE, nullptr, g_log_malloc_list, g_user_defined_type_list,
                         data_source, proto_version, log_struct_list, private_flags, malloc_source)) != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 6 Error (Data Source)");
        return err;
    }
    printDataSource(*data_source);

    if ((err = protocol2(client_input, UDA_PROTOCOL_SIGNAL, XDR_RECEIVE, nullptr, g_log_malloc_list, g_user_defined_type_list,
                         signal_rec, proto_version, log_struct_list, private_flags, malloc_source)) != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 7 Error (Signal)");
        return err;
    }
    printSignal(*signal_rec);

    if ((err = protocol2(client_input, UDA_PROTOCOL_SIGNAL_DESC, XDR_RECEIVE, nullptr, g_log_malloc_list, g_user_defined_type_list,
                         signal_desc, proto_version, log_struct_list, private_flags, malloc_source)) != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 8 Error (Signal Desc)");
        return err;
    }
    printSignalDesc(*signal_desc);
#endif

    return err;
}

#ifndef FATCLIENT
// A result the server sent as a success and receiveDataBlockList refused: unlike a request that failed at the server it
// has data, and everything that follows a successful result in the reply.
static bool refusedOnReceipt(const DATA_BLOCK& block)
{
    return block.errcode == UDA_AMBIGUOUS_LONG && block.data_n > 0;
}

// The metadata slot of one result of a batch reply: whether there is any (a failed request has none), then the records
static int fetchBatchMetadata(XDR* input, DATA_BLOCK& block, LOGSTRUCTLIST* log_struct_list, unsigned int private_flags,
                              int malloc_source, int version)
{
    bool_t present = FALSE;
    if (!xdr_bool(input, &present) || (present != (block.errcode == 0 || refusedOnReceipt(block)))) {
        UDA_THROW_ERROR(UDA_PROTOCOL_ERROR_8, "Invalid batch metadata slot");
    }
    if (!present) {
        return 0;
    }

    int err = allocMeta(&block.data_system, &block.system_config, &block.data_source, &block.signal_rec,
                        &block.signal_desc);
    if (err != 0) {
        return err;
    }
    return fetchMeta(input, block.data_system, block.system_config, block.data_source, block.signal_rec,
                     block.signal_desc, log_struct_list, private_flags, malloc_source, version);
}

// The request an error reply of a batch is attributed to, or -1. An index that is unreadable or invalid is a
// protocol violation by the server: it is logged and the server's own error stands, unattributed. If the index is
// num_requests the stream is out of step (the data block count was read in its place), so *desynchronised is set and
// the caller must not keep the connection.
int readBatchFailureIndex(XDR* input, int num_requests, bool collect, bool* desynchronised)
{
    if (desynchronised != nullptr) {
        *desynchronised = false;
    }
    int index = -1;
    if (!xdr_int(input, &index)) {
        UDA_LOG(UDA_LOG_WARN, "Protocol violation: batch error reply without a failure index\n");
        if (desynchronised != nullptr) {
            *desynchronised = true;
        }
        return -1;
    }
    if (index < -1 || index >= num_requests || (collect && index != -1)) {
        UDA_LOG(UDA_LOG_WARN, "Protocol violation: invalid batch failure index %d (%d requests, %s)\n", index,
                num_requests, collect ? "collect, which never attributes a failure" : "raise");
        if (desynchronised != nullptr) {
            *desynchronised = index == num_requests;
        }
        return -1;
    }
    return index;
}

static const char* receiveErrorMessage(int err)
{
    return err == UDA_INVALID_ERROR_MODEL ? "The server sent an invalid error model: it has too many parameters "
                                            "(upgrade the server or correct its plugin)"
                                          : "Protocol 2 Error (Failure Receiving Data Block)";
}

// Reads the reply to a request sent with CLIENTFLAG_BATCH_REPLY (docs/protocol/protocol-11.md): the data block
// list, one block per request in request order, then, if metadata was requested, one slot per block, then the
// hierarchical data of the blocks that succeeded. A block with errcode != 0 is a failed request and carries no data;
// only a collecting reply may contain one, and its handle holds the error code and message. On success `handles` holds
// one handle per request. On failure every handle issued here has been released.
int receiveBatchResults(XDR* input, const REQUEST_BLOCK* request_block, bool collect, bool get_meta,
                               CLIENT_FLAGS* client_flags, LOGSTRUCTLIST* log_struct_list, unsigned int private_flags,
                               int malloc_source, int version, std::vector<int>& handles, int* failed_index)
{
    DATA_BLOCK_LIST received{};
    int err = receiveDataBlockList(input, &received, version, request_block->num_requests);
    if (err != 0) {
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, receiveErrorMessage(err));
        return err;
    }

    for (int i = 0; i < received.count && err == 0; ++i) {
        DATA_BLOCK& block = received.data[i];
        if (refusedOnReceipt(block) && !collect) {
            err = block.errcode;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, uda::AMBIGUOUS_LONG_FROM_SERVER);
            if (failed_index != nullptr) {
                *failed_index = i;
            }
        } else if (block.errcode != 0 && !refusedOnReceipt(block) && (!collect || block.data_n != 0 || block.opaque_type != UDA_OPAQUE_TYPE_UNKNOWN)) {
            err = UDA_PROTOCOL_ERROR_2;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Invalid batch error block");
        } else if (get_meta) {
            err = fetchBatchMetadata(input, block, log_struct_list, private_flags, malloc_source, version);
        }
    }

    for (int i = 0; i < received.count && err == 0; ++i) {
        DATA_BLOCK& block = received.data[i];
        int handle;
        try {
            handle = udaGetNewDataHandleWithoutReuse(); // A batch must not recycle the handles of its own items
        } catch (const std::bad_alloc&) {
            handle = ERROR_ALLOCATING_DATA_BOCK_HEAP;
        }
        if (handle < 0) {
            err = handle;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Unable to allocate result handle");
            break;
        }
        handles[i] = handle;
        DATA_BLOCK* data_block = getIdamDataBlock(handle);
        copyDataBlock(data_block, &block);
        data_block->handle = handle;
        initDataBlock(&block); // Ownership, including that of the metadata, now belongs to the handle
        copyClientBlock(&data_block->client_block, client_flags);
        data_block->client_block.get_meta = data_block->data_source != nullptr;
        const bool refused = refusedOnReceipt(*data_block);
        if (data_block->errcode == 0 || refused) { // A request that failed at the server has no hierarchical data
            const int errors_before = udaNumErrors();
            err = fetchHierarchicalData(input, data_block, log_struct_list, private_flags, malloc_source, version);
            if (err == UDA_STRUCTURE_ERR_REFUSED && collect) {
                // The fault is in the data of this request and the stream is in step: each of the others is received
                // from the start of a record. Its block becomes that of a failed request
                char message[STRING_LENGTH];
                udaDiscardErrorsSince(errors_before, message, sizeof(message));
                udaFree(handle);
                data_block->handle = handle;
                copyClientBlock(&data_block->client_block, client_flags);
                data_block->errcode = UDA_STRUCTURE_ERR_REFUSED;
                snprintf(data_block->error_msg, sizeof(data_block->error_msg), "%s", message);
                err = 0;
            }
        }
        if (refused) {
            // Now that all of it has been read, keep the error only
            freeMeta(*data_block);
            freeDataBlock(data_block);
            initDataBlock(data_block);
            data_block->handle = handle;
            data_block->errcode = UDA_AMBIGUOUS_LONG;
            snprintf(data_block->error_msg, sizeof(data_block->error_msg), "%s", uda::AMBIGUOUS_LONG_FROM_SERVER);
            copyClientBlock(&data_block->client_block, client_flags);
            data_block->client_block.get_meta = false;
        }
    }

    for (int i = 0; i < received.count; ++i) {
        freeMeta(received.data[i]);
    }
    freeDataBlockList(&received);

    if (err != 0) {
        for (int& handle : handles) {
            if (handle >= 0) {
                udaFree(handle);
                handle = -1;
            }
        }
    }
    return err;
}
#endif

CLIENT_FLAGS* udaClientFlags()
{
    static thread_local CLIENT_FLAGS client_flags = {};
    return &client_flags;
}

unsigned int* udaPrivateFlags()
{
    static unsigned int private_flags = 0;
    return &private_flags;
}


// How a batch call (idamClientBatch) differs from a plain request. Absent for idamClient.
struct BatchCall {
    bool collect = false;   // Failed requests are reported per request rather than failing the call
    int failed_index = -1;  // Out: the request a failed call is attributed to; -1 when unknown or not attributable
};

static int idamClient(REQUEST_BLOCK* request_block, int* indices, BatchCall* batch)
{
    // Efficient reduced (filled) tcp packet protocol for efficiency over large RTT fat pipes
    // This client version will only be able to communicate with a version 7+ server

    int err;

    int serverside = 0;

#ifndef FATCLIENT
    bool extended_batch = false; // The server was asked for, and will send, the BATCH_REPLY layout
    if (batch != nullptr) {
        batch->failed_index = -1;
    }
#  ifndef SECURITYENABLED
    static int startupStates;
#  endif // !SECURITYENABLED
    static bool warned_dim_compression = false; // once per connection
#endif // !FATCLIENT

    static bool system_startup = true;

    static bool reopen_logs = false;
    static XDR* client_input = nullptr;
    static XDR* client_output = nullptr;
    static int malloc_source = UDA_MALLOC_SOURCE_NONE;

#ifndef FATCLIENT
    g_client_input = &client_input; // needed for udaFreeAll
    g_client_output = &client_output; // needed for udaFreeAll
#endif

    LOGSTRUCTLIST log_struct_list;
    initLogStructList(&log_struct_list);

    unsigned int* private_flags = udaPrivateFlags();
    CLIENT_FLAGS* client_flags = udaClientFlags();
    client_flags->alt_rank = 0;
    // currently no way of knowing if this has been set by udaSetProperty except that it probably won't be 0
    if (client_flags->user_timeout == 0) {
        client_flags->user_timeout = TIMEOUT;
    }

    time_t protocol_time;            // Time a Conversation Occured

    if (system_startup && getenv("UDA_TIMEOUT")) {
        client_flags->user_timeout = (int)strtol(getenv("UDA_TIMEOUT"), nullptr, 10);
    }

    //------------------------------------------------------------------------------
    // Open the Socket if this is the First call for Data or the server is known to be dead
    //
    // If this is Not the First Call then assume the server is asleep and waiting for a request
    // Check the time since last Call for Data does not exceed a threshold:
    //  If threshold exceeded then assume the Server has closed down.
    //      => Close old Socket (the server will automatically die if awake)
    //      => Open New Connection and use the Startup Protocol
    //
    //------------------------------------------------------------------------------
    //-------------------------------------------------------------------------
    // Initialise the Error Stack before Accessing Data

    initServerBlock(&server_block, 0); // Reset previous Error Messages from the Server & Free Heap
    initUdaErrorStack();

    //-------------------------------------------------------------------------
    // Initialise Protocol Timings (in Debug Mode only)

    time(&protocol_time);

    DATA_BLOCK_LIST cached_data_block_list;
    cached_data_block_list.count = request_block->num_requests;
    cached_data_block_list.data = (DATA_BLOCK*)malloc(cached_data_block_list.count * sizeof(DATA_BLOCK));

    //------------------------------------------------------------------------------
    // Error Trap: Some Errors are Fatal => Server Destroyed & Connections Closed

    // *** change error management when large RTT involved - why destroy the server if not warranted?

    bool data_received = false;
    std::vector<int> data_block_indices(request_block->num_requests);
    std::fill(data_block_indices.begin(), data_block_indices.end(), -1);

    DATA_SYSTEM* data_system = nullptr;
    SYSTEM_CONFIG* system_config = nullptr;
    DATA_SOURCE* data_source = nullptr;
    SIGNAL* signal_rec = nullptr;
    SIGNAL_DESC* signal_desc = nullptr;

    do {

        if (tv_server_start == 0) {
            time(&tv_server_start);    // First Call: Start the Clock
        }

		ENVIRONMENT* environment = getIdamClientEnvironment();

#ifndef FATCLIENT   // <========================== Client Server Code Only
#  ifndef NOLIBMEMCACHED
        static uda::cache::UdaCache* cache;

        int num_cached = 0;
        for (int i = 0; clientCacheAllowed() && i < request_block->num_requests; ++i) {
            auto request = &request_block->requests[i];
            DATA_BLOCK* data_block = &cached_data_block_list.data[i];
            int rc = check_file_cache(request, &data_block, g_log_malloc_list, g_user_defined_type_list,
                                      &log_struct_list, client_flags, *private_flags, malloc_source, environment->protocol_version);
            if (rc >= 0) {
                request_block->requests[i].request = REQUEST_CACHED;
                ++num_cached;
                continue;
            }
            rc = check_mem_cache(cache, request, &data_block, g_log_malloc_list, g_user_defined_type_list,
                                 &log_struct_list, client_flags, *private_flags, malloc_source, environment->protocol_version);
            if (rc >= 0) {
                request_block->requests[i].request = REQUEST_CACHED;
                ++num_cached;
                continue;
            }
        }
        UDA_LOG(UDA_LOG_DEBUG, "Number of cached requests: %d\n", num_cached);
#  endif // !NOLIBMEMCACHED

        //-------------------------------------------------------------------------
        // Manage Multiple UDA Server connections ...
        //
        // Instance a new server on the same Host/Port or on a different Host/port

        // A cancel at the tail of the previous get (after its reply was read) leaves the session aborted: only this
        // thread closes it and destroys the XDR streams. Do this before reconnect(), so the aborted socket cannot be
        // kept in the pool as open. A cancel while idle does nothing, as no get scope is active.
        runGetStartHook(1);
        if (connectionCancelled()) {
            if (cancelSentSinceGetStart()) {
                // The cancel arrived after this get began, so it was meant for it: the get ends here. The aborted
                // session stays marked until the error exit closes it, as for a cancel during the request.
                err = UDA_REQUEST_CANCELLED;
                break;
            }
            closedown(ClosedownType::CLOSE_SOCKETS, nullptr, client_input, client_output, &reopen_logs);
        }

        if (environment->server_reconnect || environment->server_change_socket) {
            err = reconnect(environment, &client_input, &client_output, &tv_server_start, &client_flags->user_timeout);
            if (err) {
                break;
            }
        }

        runGetStartHook(2);

        //-------------------------------------------------------------------------
        // Server Age (secs) = Time since the Server was last called

        time(&tv_server_end);
        long age = (long)tv_server_end - (long)tv_server_start;

        UDA_LOG(UDA_LOG_DEBUG, "Start: %ld    End: %ld\n", (long)tv_server_start, (long)tv_server_end);
        UDA_LOG(UDA_LOG_DEBUG, "Server Age: %ld\n", age);

        //-------------------------------------------------------------------------
        // Server State: Is the Server Dead? (Age Dependent)

        bool initServer = true;

        if (age >= client_flags->user_timeout - 2) {
            // Assume the Server has Self-Destructed so Instantiate a New Server
            UDA_LOG(UDA_LOG_DEBUG, "Server Age Limit Reached %ld\n", (long)age);
            UDA_LOG(UDA_LOG_DEBUG, "Server Closed and New Instance Started\n");

            // Close the Existing Socket and XDR Stream: Reopening will Instance a New Server
            closedown(ClosedownType::CLOSE_SOCKETS, nullptr, client_input, client_output, &reopen_logs);
        } else if (connectionOpen()) {
            // Assume the Server is Still Alive
            if (client_output->x_ops == nullptr || client_input->x_ops == nullptr) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, 999, "XDR Streams are Closed!");
                UDA_LOG(UDA_LOG_DEBUG, "XDR Streams are Closed!\n");
                closedown(ClosedownType::CLOSE_SOCKETS, nullptr, client_input, client_output, &reopen_logs);
                initServer = true;
            } else {
                initServer = false;
                xdrrec_eof(client_input); // Flush input socket
            }
        }

        //-------------------------------------------------------------------------
        // Open a Socket and Connect to the UDA Data Server (Multiple Servers?)

        if (initServer) {
            authentication_needed = 1;
#  ifndef FATCLIENT
            warned_dim_compression = false;
#  endif
#  if !defined(FATCLIENT) && !defined(SECURITYENABLED)
            startupStates = 0;
#  endif
			time(&tv_server_start);        // Start the Clock again: Age of Server

            //-------------------------------------------------------------------------
            // Create the XDR Record Streams
            std::tie(client_input, client_output) = clientCreateXDRStream();

			UDA_LOG(UDA_LOG_DEBUG, "RC Creating connection\n");
            if ((createConnection(client_input, client_output, &tv_server_start, client_flags->user_timeout, client_version)) != 0) {
                err = NO_SOCKET_CONNECTION;
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "No Socket Connection to Server");
                break;
            }
        }

        //-------------------------------------------------------------------------
        // Connect to the server with SSL (X509) authentication

#  if defined(SSLAUTHENTICATION) && !defined(FATCLIENT)
        // Create the SSL binding and context, and verify the server certificate
        if (initServer) {
            // Create the SSL context and load certificates. This must follow
            // createConnection(): that is where the target host-list entry and any SSL://
            // prefix are recorded, and the TLS mode is resolved from them.
            AUTH_LOG(UDA_LOG_DEBUG, "Auth: initialising TLS context\n");
            err = initUdaClientSSL();
            // The TLS state and XDR streams now belong to this connection alone: any other open connection (a plain
            // one kept from before) can no longer be used through them, also if this one fails.
            // A plain connection (TLS disabled for it) leaves the others alone: they stay usable by socket number.
            if (err != 0 || !getUdaClientSSLDisabled()) {
                closeOtherConnections();
            }
            if (err != 0) {
                break;
            }
            // The XDR streams were created before the TLS mode was known, and they bind
            // plain-socket or SSL read/write callbacks at creation. Rebuild them now that
            // initUdaClientSSL() has settled it. They are static, so the pointers that
            // createConnection() stored in the socket list stay valid.
            if (client_input->x_ops != nullptr) {
                xdr_destroy(client_input);
            }
            if (client_output->x_ops != nullptr) {
                xdr_destroy(client_output);
            }
            std::tie(client_input, client_output) = clientCreateXDRStream();
            AUTH_LOG(UDA_LOG_DEBUG, "Auth: initiating TLS handshake\n");
            if ((err = startUdaClientSSL()) != 0) {
                break;
            }
        }
#  elif !defined(FATCLIENT)
        // This client was not compiled with TLS support.  Fail early if TLS is requested
        // so the user gets a clear message instead of a cryptic XDR/socket error.
        // A misspelt mode would read as off and send everything in the clear, so refuse it as a TLS build does.
        if (!isValidTlsModeEnv("UDA_CLIENT_TLS_MODE")) {
            const std::string msg = tlsModeErrorMessage("UDA_CLIENT_TLS_MODE");
            AUTH_LOG(UDA_LOG_ERROR, "Auth: %s\n", msg.c_str());
            err = UDA_TLS_ERR_CONFIG_INVALID;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, msg.c_str());
            break;
        }
        if (getClientTlsMode() != TlsMode::Off) {
            const char* var = tlsModeSourceVar("UDA_CLIENT_TLS_MODE", "UDA_CLIENT_SSL_AUTHENTICATE");
            const std::string msg = std::string("TLS requested by ") + var + "=" + std::getenv(var)
                + " but this UDA client was built without SSLAUTHENTICATION support; rebuild with "
                  "SSLAUTHENTICATION enabled or set UDA_CLIENT_TLS_MODE=off";
            AUTH_LOG(UDA_LOG_ERROR, "Auth: %s\n", msg.c_str());
            err = UDA_TLS_ERR_CONFIG_INVALID;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, msg.c_str());
            break;
        }
#  endif

        //-------------------------------------------------------------------------

        // Opening or replacing the session discards the record that it was aborted, so look again now that the session
        // this get will use is settled: a cancel that returned 1 before this point must still end the get.
        if (cancelSentSinceGetStart()) {
            err = UDA_REQUEST_CANCELLED;
            break;
        }
#else       // <========================== End of Client Server Code Only
        bool initServer = true;
#endif      // <========================== End of FatClient Code Only

        //-------------------------------------------------------------------------
        // Initialise the Client/Server Structures

        if (initServer && system_startup) {
			UDA_LOG(UDA_LOG_DEBUG, "RC InitServer and system startup\n");
            userid(client_username);
            initClientBlock(&client_block, client_version, client_username);
            system_startup = false; // Don't call again!
        }

		UDA_LOG(UDA_LOG_DEBUG, "Starting with protocol version = %d\n",environment->protocol_version);
		if (environment->protocol_version == -1) {
			UDA_LOG(UDA_LOG_DEBUG, "Undefined protocol version. Setting to %d\n",client_version);
			environment->protocol_version = client_version;
		}

        // Update the Private Flags

        char* env = nullptr;

#ifndef FATCLIENT
        if ((env = getenv("UDA_PRIVATEFLAGS")) != nullptr) {
            setIdamPrivateFlag(atoi(env));
        }
#endif

        updateClientBlock(&client_block, client_flags, *private_flags); // Allows User to Change Properties at run-time

        // Operating System Name
#ifndef _MSC_VER
        if ((env = getenv("OSTYPE")) != nullptr) {
            strcpy(client_block.OSName, env);
        }
#else
        if ((env = getenv("OS")) != nullptr) {
            strcpy(client_block.OSName, env);
        }
#endif
        // Client's study DOI

        if ((env = getenv("UDA_CLIENT_DOI")) != nullptr) {
            strcpy(client_block.DOI, env);
        }

        printClientBlock(client_block);

#ifndef FATCLIENT   // <========================== Client Server Code Only

#ifdef SECURITYENABLED

        // Legacy, and not built: no CMake option defines SECURITYENABLED, so this branch is dead code at 2.10. If it
        // is revived it must call attachHandshakeToken/detachToken around its own CLIENT_BLOCK sends, as the branch
        // below does; it attaches no bearer token today.

        // Client/Server connection is established but neither the server nor the user identity has been authenticated.
        // Client initiates the process by sending an encrypted token with its claim of identity.
        // The multi-step dialogue between client and server tests the identity claims of both.
        // Authentication occurs at server startup only.
        // Once passed, the original data request is processed.

        // TBD:
        // Additional tests of identity will be included in consequent client/server dialogue to maintain authenticated state.
        // If the connection breaks and the client has to start a new connection to the same host, the last good exchanged token
        // (within a very short time window) can be used to byepass the multi-RTT cost of authentication.
        // Use asynchronous encrypted caching to manage these short-lived session tokens. Use a key based on originating IP address and claimed identity.

        // When a server is a regular server and connects to another server as a data source, then the originating server has
        // to authenticate as if a client. The originating client has also to authenticate with the final server.

        // When a server is acting as a simple proxy it passes all requests onwards without authentication - it does not
        // interpret the data access request.

        initSecurityBlock(&client_block.securityBlock);
        initSecurityBlock(&server_block.securityBlock);

        if (authenticationNeeded) {

            // generate token A and encrypt with the server public key
            // send Client_block: the client certificate and encrypted token A

            unsigned short authenticationStep = 1;     // Client Certificate authenticated by server

            if ((err = clientAuthentication(&client_block, &server_block, authenticationStep)) != 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Client or Server Authentication Failed #1");
                break;
            }

            // receive server_block
            // decrypt tokens A, B using private key
            // Test token A is identical to that sent in step 1 => test server has a valid private key

            authenticationStep = 5;

            if ((err = clientAuthentication(&client_block, &server_block, authenticationStep)) != 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Client or Server Authentication Failed #5");
                break;
            }

            // encrypt token B with the server public key       => send proof client has a valid private key (paired with public key from certificate)
            // send client block

            authenticationStep = 6;

            if ((err = clientAuthentication(&client_block, &server_block, authenticationStep)) != 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Client or Server Authentication Failed #6");
                break;
            }

            // receive server_block
            // decrypt new token B using private key        => proof server has a valid private key == server authenticated
            // encrypt new token B with the server public key   => maintain authentication

            authenticationStep = 8;

            if ((err = clientAuthentication(&client_block, &server_block, authenticationStep)) != 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Client or Server Authentication Failed #8");
                break;
            }

            authenticationNeeded = 0;  // Both Client and Server have been mutually authenticated
        }

#else

        //-------------------------------------------------------------------------
        // Client and Server States at Startup only (1 RTT)
        // Will be passed during mutual authentication step

        if (!startupStates) {

			UDA_LOG(UDA_LOG_DEBUG, "Into startupStates\n");
            // Flush (mark as at EOF) the input socket buffer (before the exchange begins)

            int protocol_id = UDA_PROTOCOL_CLIENT_BLOCK;      // Send Client Block (proxy for authenticationStep = 6)

            // The token rides on this message only
            if ((err = attachHandshakeToken(&client_block)) != 0) {
                break;
            }

            err = protocol2(client_output, protocol_id, XDR_SEND, nullptr, g_log_malloc_list, g_user_defined_type_list,
                            &client_block, environment->protocol_version, &log_struct_list, *private_flags,
                            malloc_source);
            detachToken(&client_block); // however the send went
            if (err != 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 10 Error (Client Block)");
                UDA_LOG(UDA_LOG_DEBUG, "Error Sending Client Block\n");
                break;
            }

            if (!(xdrrec_endofrecord(client_output, 1))) { // Send data now
                err = UDA_PROTOCOL_ERROR_7;
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 7 Error (Client Block)");
                UDA_LOG(UDA_LOG_DEBUG, "Error xdrrec_endofrecord after Client Block\n");
                break;
            }

            // Flush (mark as at EOF) the input socket buffer (start of wait for data)

            // Wait for data, then position buffer reader to the start of a new record
            if (!(xdrrec_skiprecord(client_input))) {
                err = UDA_PROTOCOL_ERROR_5;
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 5 Error (Server Block)");
                UDA_LOG(UDA_LOG_DEBUG, "Error xdrrec_skiprecord prior to Server Block\n");
                break;
            }

            protocol_id = UDA_PROTOCOL_SERVER_BLOCK;      // Receive Server Block: Server Aknowledgement (proxy for authenticationStep = 8)

            if ((err = protocol2_serv(client_input, protocol_id, XDR_RECEIVE, nullptr, g_log_malloc_list, g_user_defined_type_list,
                                 &server_block, environment->protocol_version, &log_struct_list, *private_flags,
                                 malloc_source,&(environment->server_version))) != 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 11 Error (Server Block #1)");
                // Assuming the server_block is corrupted, replace with a clean copy to avoid concatonation problems
                server_block.idamerrorstack.nerrors = 0;
                UDA_LOG(UDA_LOG_DEBUG, "Error receiving Server Block\n");
                break;
            }

            // Flush (mark as at EOF) the input socket buffer (not all server state data may have been read - version dependent)

            int rc = xdrrec_eof(client_input);

            UDA_LOG(UDA_LOG_DEBUG, "Server Block Received\n");
            UDA_LOG(UDA_LOG_DEBUG, "xdrrec_eof rc = %d [1 => no more input]\n", rc);
            printServerBlock(server_block);

            // Protocol Version: Lower of the client and server version numbers
            // This defines the set of elements within data structures passed between client and server
            // Must be the same on both sides of the socket
            environment->protocol_version = std::min(client_block.version, server_block.version);

            if (server_block.idamerrorstack.nerrors > 0) {
                err = server_block.idamerrorstack.idamerror[0].code;      // Problem on the Server Side!
                break;
            }

            startupStates = 1;

        } // startupStates

#endif  // not SECURITYENABLED

        //-------------------------------------------------------------------------
        // Check the Server version is not older than this client's version

        UDA_LOG(UDA_LOG_DEBUG, "protocolVersion %d\n", environment->protocol_version);
        UDA_LOG(UDA_LOG_DEBUG, "Client Version  %d\n", client_block.version);
        UDA_LOG(UDA_LOG_DEBUG, "Server Version  %d\n", server_block.version);

        // Only a protocol 11 server honours the request for uncompressed dimensions: an older one applies its own
        // compression, which is not always exact
        if (client_flags->no_dim_compression && environment->protocol_version < UDA_PROTOCOL_2_10
            && !warned_dim_compression) {
            warned_dim_compression = true;
            UDA_LOG(UDA_LOG_WARN, "No dimension compression was requested, but the server (protocol version %d) is older "
                    "than 2.10 and ignores the request: it compresses regular dimensions in its own way, which may not "
                    "reproduce them exactly\n", environment->protocol_version);
        }

        //-------------------------------------------------------------------------
        // Flush to EOF the input buffer (start of wait for new data) necessary when Zero data waiting but not an EOF!

        int rc = 0;
        if (!(rc = xdrrec_eof(client_input))) { // Test for an EOF

            UDA_LOG(UDA_LOG_DEBUG, "xdrrec_eof rc = %d => more input when none expected!\n", rc);

            int count = 0;
            char temp;

            do {
                rc = xdr_char(client_input, &temp);                  // Flush the input (limit to 64 bytes)

                if (rc) {
                    UDA_LOG(UDA_LOG_DEBUG, "[%d] [%c]\n", count++, temp);
                }
            } while (rc && count < 64);

            if (count > 0) {   // Error if data is waiting
                err = 999;
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err,
                             "Data waiting in the input data buffer when none expected! Please contact the system administrator.");
                UDA_LOG(UDA_LOG_DEBUG, "[%d] excess data bytes waiting in input buffer!\n", count++);
                break;
            }

            rc = xdrrec_eof(client_input);          // Test for an EOF

            if (!rc) {
                rc = xdrrec_skiprecord(client_input);    // Flush the input buffer (Zero data waiting but not an EOF!)
            }

            rc = xdrrec_eof(client_input);          // Test for an EOF

            if (!rc) {
                err = 999;
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err,
                             "Corrupted input data stream! Please contact the system administrator.");
                UDA_LOG(UDA_LOG_DEBUG, "Unable to flush input buffer!!!\n");
                break;
            }

            UDA_LOG(UDA_LOG_DEBUG, "xdrrec_eof rc = 1 => no more input, buffer flushed.\n");
        }

        //-------------------------------------------------------------------------
        // Send the Client Block

#ifndef FATCLIENT
        // The batch bits are per call: never inherited from the client's properties (or UDA_FLAGS) and not left
        // behind for the next request.
        client_block.clientFlags &= ~(CLIENTFLAG_BATCH_REPLY | CLIENTFLAG_BATCH_COLLECT);
        if (batch != nullptr) {
            // Peers older than protocol 11 do not understand the flags and reply in the legacy layout, which
            // has no room for per-request errors or per-request metadata.
            extended_batch = environment->protocol_version >= UDA_PROTOCOL_2_10;
            if (extended_batch) {
                client_block.clientFlags |= CLIENTFLAG_BATCH_REPLY;
                if (batch->collect) {
                    client_block.clientFlags |= CLIENTFLAG_BATCH_COLLECT;
                }
            } else if (batch->collect || (request_block->num_requests > 1 && client_block.get_meta)) {
                err = UDA_BATCH_UNSUPPORTED;
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err,
                             batch->collect ? "Collecting batch errors requires UDA protocol version 11 or newer"
                                            : "Metadata for each request of a batch requires UDA protocol version 11 "
                                              "or newer");
                serverside = 1; // Nothing has been sent: the connection is still ready for a request
                break;
            }
        }
#endif

        int protocol_id = UDA_PROTOCOL_CLIENT_BLOCK;      // Send Client Block

        if ((err = protocol2(client_output, protocol_id, XDR_SEND, nullptr, g_log_malloc_list, g_user_defined_type_list,
                             &client_block, environment->protocol_version, &log_struct_list, *private_flags,
                             malloc_source)) != 0) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 10 Error (Client Block)");
            break;
        }


        //-------------------------------------------------------------------------
        // Send the Client Request

        protocol_id = UDA_PROTOCOL_REQUEST_BLOCK;     // This is what the Client Wants

        if ((err = protocol2(client_output, protocol_id, XDR_SEND, nullptr, g_log_malloc_list, g_user_defined_type_list,
                             request_block, environment->protocol_version, &log_struct_list, *private_flags,
                             malloc_source)) != 0) {
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 1 Error (Request Block)");
            break;
        }

        //------------------------------------------------------------------------------
        // Pass the PUTDATA structure

        for (int i = 0; i < request_block->num_requests; ++i) {
            REQUEST_DATA* request = &request_block->requests[i];

            if (request->put) {
                protocol_id = UDA_PROTOCOL_PUTDATA_BLOCK_LIST;

                if ((err = protocol2(client_output, protocol_id, XDR_SEND, nullptr, g_log_malloc_list, g_user_defined_type_list,
                                     &(request->putDataBlockList), environment->protocol_version, &log_struct_list,
                                     *private_flags, malloc_source)) != 0) {
                    addIdamError(UDA_CODE_ERROR_TYPE, __func__, err,
                                 "Protocol 1 Error (sending putDataBlockList from Request Block)");
                    break;
                }
            }
        }

        //------------------------------------------------------------------------------
        // Send the Full TCP packet and wait for the returned data

        if (!(rc = xdrrec_endofrecord(client_output, 1))) {
            err = UDA_PROTOCOL_ERROR_7;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Protocol 7 Error (Request Block & putDataBlockList)");
            break;
        }

        UDA_LOG(UDA_LOG_DEBUG, "****** Outgoing tcp packet sent without error. Waiting for data.\n");

        if (!xdrrec_skiprecord(client_input)) {
            err = UDA_PROTOCOL_ERROR_5;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, " Protocol 5 Error (Server & Data Structures)");
            break;
        }

        UDA_LOG(UDA_LOG_DEBUG, "****** Incoming tcp packet received without error. Reading...\n");

        //------------------------------------------------------------------------------
        // Receive the Server State/Aknowledgement that the Data has been Accessed
        // Just in case the Server has crashed!

        UDA_LOG(UDA_LOG_DEBUG, "Waiting for Server Status Block\n");

        if ((err = protocol2_serv(client_input, UDA_PROTOCOL_SERVER_BLOCK, XDR_RECEIVE, nullptr, g_log_malloc_list,
                             g_user_defined_type_list, &server_block, environment->protocol_version, &log_struct_list,
                             *private_flags, malloc_source,&(environment->server_version))) != 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Protocol 11 Error (Server Block #2) = %d\n", err);
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, " Protocol 11 Error (Server Block #2)");
            // Assuming the server_block is corrupted, replace with a clean copy to avoid future concatonation problems
            server_block.idamerrorstack.nerrors = 0;
            break;
        }

        UDA_LOG(UDA_LOG_DEBUG, "Server Block Received\n");
        printServerBlock(server_block);

        serverside = 0;

        if (server_block.idamerrorstack.nerrors > 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Server Block passed Server Error State %d\n", err);
            err = server_block.idamerrorstack.idamerror[0].code;      // Problem on the Server Side!
            UDA_LOG(UDA_LOG_DEBUG, "Server Block passed Server Error State %d\n", err);
            serverside = 1;        // Most Server Side errors are benign so don't close the server
            if (err == UDA_AUTH_ERR_TOKEN_EXPIRED) {
                serverside = 0; // the server closes the connection after this reply: close ours too, so the next request reconnects
            }
            if (extended_batch) {
                // The BATCH_REPLY error reply carries the request the error is attributed to
                bool desynchronised = false;
                batch->failed_index = readBatchFailureIndex(client_input, request_block->num_requests, batch->collect,
                                                           &desynchronised);
                if (desynchronised) {
                    // The stream cannot be trusted: close the connection rather than keep it. The exit path closes only
                    // for err != 0 && !serverside, and the server's error is a code the server sent, so make sure of it.
                    serverside = 0;
                    if (err == 0) {
                        err = UDA_PROTOCOL_ERROR_2;
                    }
                }
            }
            if (err == 0) {
                // Only an older server reports a failure with code 0, and it then sends the data all the same: close the
                // connection, so that the next request does not read them as its reply
                serverside = 0;
                err = ERROR_CONDITION_UNKNOWN;
            }
            break;
        }

#endif  // not FATCLIENT            // <===== End of Client Server Only Code

        //------------------------------------------------------------------------------
        // Return Database Meta Data if User Requests it

#ifndef FATCLIENT
        if (client_block.get_meta && !extended_batch) { // BATCH_REPLY carries the metadata with each result
#else
        if (client_block.get_meta) {
#endif
            if ((err = allocMeta(&data_system, &system_config, &data_source, &signal_rec, &signal_desc)) != 0) {
                break;
            }
            if ((err = fetchMeta(client_input, data_system, system_config, data_source, signal_rec, signal_desc,
                                 &log_struct_list, *private_flags, malloc_source, environment->protocol_version)) != 0) {
                break;
            }
        }

#ifndef FATCLIENT   // <========================== Client Server Code Only

        //------------------------------------------------------------------------------
        // Fetch the data Block

        if (extended_batch) {
            if ((err = receiveBatchResults(client_input, request_block, batch->collect, client_block.get_meta,
                                           client_flags, &log_struct_list, *private_flags, malloc_source,
                                           environment->protocol_version, data_block_indices,
                                           &batch->failed_index)) != 0) {
                break;
            }

            for (int i = 0; i < request_block->num_requests; ++i) {
                DATA_BLOCK* data_block = getIdamDataBlock(data_block_indices[i]);
                if (data_block->errcode == 0 && getIdamDataStatus(data_block_indices[i]) == MIN_STATUS &&
                    !client_flags->get_bad) {
                    // As for any request: unusable data is an error of that request, not of the call
                    data_block->errcode = DATA_STATUS_BAD;
                    strcpy(data_block->error_msg, "Data Status is BAD ... Data are Not Usable!");
                }
                if (data_block->errcode != 0) {
                    continue;
                }

                if ((client_flags->flags & CLIENTFLAG_FILECACHE) && clientCacheAllowed()) {
                    REQUEST_BLOCK item_request{1, &request_block->requests[i]};
                    udaFileCacheWrite(data_block, &item_request, g_log_malloc_list, g_user_defined_type_list,
                                      environment->protocol_version, &log_struct_list, *private_flags, malloc_source);
                }
#  ifndef NOLIBMEMCACHED
                if (cache != nullptr && (client_flags->flags & CLIENTFLAG_CACHE) && clientCacheAllowed()) {
                    cache_write(cache, &request_block->requests[i], data_block, g_log_malloc_list,
                                g_user_defined_type_list, *environment, environment->protocol_version,
                                client_flags->flags, &log_struct_list, *private_flags, malloc_source);
                }
#  endif // !NOLIBMEMCACHED
            }

            data_received = true;
            break; // Nothing follows the results of a batch reply
        }

        DATA_BLOCK_LIST recv_data_block_list;
        initDataBlockList(&recv_data_block_list);

        if ((err = protocol2(client_input, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_RECEIVE, nullptr, g_log_malloc_list,
                             g_user_defined_type_list, &recv_data_block_list, environment->protocol_version,
                             &log_struct_list, *private_flags, malloc_source)) != 0) {
            UDA_LOG(UDA_LOG_DEBUG, "Protocol 2 Error (Failure Receiving Data Block)\n");

            if (err == UDA_AMBIGUOUS_LONG) {
                freeDataBlockList(&recv_data_block_list);
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, uda::AMBIGUOUS_LONG_FROM_SERVER);
                break;
            }
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, receiveErrorMessage(err));
            break;
        }

        // Not needed for a batch reply (above), which only a server from 2.10 on sends
        for (int i = 0; i < recv_data_block_list.count && err == 0; ++i) {
            if (uda::hasAmbiguousLongDimension(recv_data_block_list.data[i], environment->protocol_version)) {
                err = UDA_AMBIGUOUS_LONG;
            }
        }
        if (err != 0) {
            freeDataBlockList(&recv_data_block_list);
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, uda::AMBIGUOUS_LONG_FROM_SERVER);
            break;
        }

        // A server answers each request with a data block
        if (recv_data_block_list.count < request_block->num_requests) {
            err = UDA_PROTOCOL_ERROR_2;
            addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Fewer data blocks received than requested");
            freeDataBlockList(&recv_data_block_list);
            break;
        }

        // Flush (mark as at EOF) the input socket buffer (All regular Data has been received)

        printDataBlockList(recv_data_block_list);

        std::vector<int> issued; // the handles that own what has been received so far

        for (int i = 0; i < request_block->num_requests; ++i) {
            //------------------------------------------------------------------------------
            // Allocate memory for the Data Block Structure
            // Re-use existing stale Data Blocks
            int data_block_idx = udaGetNewDataHandle();

            if (data_block_idx < 0) {            // Error
                data_block_indices[i] = -data_block_idx;
                continue;
            }

            DATA_BLOCK* data_block = getIdamDataBlock(data_block_idx);

            //           DATA_BLOCK* in_data;
            //           if (request_block->requests[i].request == REQUEST_CACHED) {
            //               in_data = &cached_data_block_list.data[i];
            //           } else {
            //               in_data = &recv_data_block_list.data[recv_idx];
            //               ++recv_idx;
            //           }

            copyDataBlock(data_block, &recv_data_block_list.data[i]);
            initDataBlock(&recv_data_block_list.data[i]); // the handle owns it now
            issued.push_back(data_block_idx);
            copyClientBlock(&data_block->client_block, client_flags);

            if (client_block.get_meta) {
                if ((err = allocMeta(
                        &data_block->data_system,
                        &data_block->system_config,
                        &data_block->data_source,
                        &data_block->signal_rec,
                        &data_block->signal_desc)) != 0) {
                    break;
                }
                *data_block->data_system = *data_system;
                *data_block->system_config = *system_config;
                *data_block->data_source = *data_source;
                *data_block->signal_rec = *signal_rec;
                *data_block->signal_desc = *signal_desc;
            }

            if ((err = fetchHierarchicalData(client_input, data_block, &log_struct_list, *private_flags, malloc_source,
                                             environment->protocol_version)) != 0) {
                break;
            }

            //------------------------------------------------------------------------------
            // Cache the data if the server has passed permission and the application (client) has enabled caching
            if ((client_flags->flags & CLIENTFLAG_FILECACHE) && clientCacheAllowed()) {
                udaFileCacheWrite(data_block, request_block, g_log_malloc_list, g_user_defined_type_list, environment->protocol_version,
                                  &log_struct_list, *private_flags, malloc_source);
            }

#  ifndef NOLIBMEMCACHED
#    ifdef CACHEDEV
            if (cache != nullptr && clientFlags & CLIENTFLAG_CACHE
                && data_block.cachePermission == UDA_PLUGIN_OK_TO_CACHE) {
#    else
            if (cache != nullptr && client_flags->flags & CLIENTFLAG_CACHE && clientCacheAllowed()) {
#    endif
                cache_write(cache, &request_block->requests[i], data_block, g_log_malloc_list, g_user_defined_type_list,
                            *environment, environment->protocol_version, client_flags->flags, &log_struct_list,
                            *private_flags, malloc_source);
            }
#  endif // !NOLIBMEMCACHED

            data_block_indices[i] = data_block_idx;
        }

        if (err != 0) { // the call fails, so none of its handles is returned
            for (const int handle : issued) {
                udaFree(handle);
            }
            freeDataBlockList(&recv_data_block_list);
            break;
        }

        data_received = true;
        free(recv_data_block_list.data);

        UDA_LOG(UDA_LOG_DEBUG, "Hierarchical Structure Block Received\n");

#else       // <========================== End of Client Server Code Only (not FATCLIENT)

        //------------------------------------------------------------------------------
        // Fat Client Server

        DATA_BLOCK_LIST data_block_list0;
        initDataBlockList(&data_block_list0);
        err = fatServer(client_block, &server_block, request_block, &data_block_list0);

        for (int i = 0; i < data_block_list0.count; ++i) {
            DATA_BLOCK* data_block0 = &data_block_list0.data[i];

            int data_block_idx = udaGetNewDataHandle();
            DATA_BLOCK* data_block = getIdamDataBlock(data_block_idx); // data blocks may have been realloc'ed
            copyDataBlock(data_block, data_block0);

            if (err != 0 || server_block.idamerrorstack.nerrors > 0) {
                if (err == 0) {
                    err = SERVER_BLOCK_ERROR;
                }

                UDA_LOG(UDA_LOG_ERROR, "Error Returned from Data Server %d\n", err);
                break;
            }

            // Decompresss Dimensional Data

            for (int i = 0; i < (int)data_block->rank; i++) {            // Expand Compressed Regular Vector
                err = uncompressDim(&(data_block->dims[i]));    // Allocate Heap as required
                err = 0;                                        // Need to Test for Error Condition!
            }

            printDataBlock(*data_block);
            data_received = true;
            data_block_indices[i] = data_block_idx;
        }

#endif      // <========================== End of FatClient Code Only
        //------------------------------------------------------------------------------
        // End of Error Trap Loop

    } while (false);

#ifndef FATCLIENT
    if (err != 0 && (connectionCancelled() || cancelSentSinceGetStart())) {
        // Whatever socket or XDR failure followed the abort is a consequence of it:
        // report one distinct error, and always close the aborted session.
        initUdaErrorStack();
        freeIdamErrorStack(&server_block.idamerrorstack);
        addIdamError(UDA_CODE_ERROR_TYPE, __func__, UDA_REQUEST_CANCELLED, "Request cancelled: server session aborted");
        err = UDA_REQUEST_CANCELLED;
        serverside = 0;
    }
#endif

    // 4 Possible Error States:
    //
    //  err == 0; newHandle = 0;   Cannot Happen: Close Server & Return an Error!
    //  err == 0; newHandle = 1;   Sleep Server & Return Handle
    //  err != 0; newHandle = 0;   Close Server (unless it has occurred server side) & Return -err
    //  err != 0; newHandle = 1;   Close Server (unless it has occurred server side) & Return Handle (Contains Error)

    UDA_LOG(UDA_LOG_DEBUG, "Error Code at end of Error Trap: %d\n", err);
    UDA_LOG(UDA_LOG_DEBUG, "serverside                     : %d\n", serverside);
    free(cached_data_block_list.data);

    cached_data_block_list.data = nullptr;

#ifndef FATCLIENT   // <========================== Client Server Code Only

    //------------------------------------------------------------------------------
    // Close all File Handles, Streams, sockets and Free Heap Memory

    // The metadata as received: each data block has its own copy. All null if none were asked for or received
    free(data_system);
    free(system_config);
    free(data_source);
    free(signal_rec);
    free(signal_desc);

    if (data_received) {
        if (err != 0 && !serverside) {
            // Close Socket & XDR Streams but Not Files
            closedown(ClosedownType::CLOSE_SOCKETS, nullptr, client_input, client_output, &reopen_logs);
        }

        for (auto data_block_idx : data_block_indices) {
            // A batch reply has marked unusable data on each request already
            if (!extended_batch && err == 0 && (getIdamDataStatus(data_block_idx)) == MIN_STATUS &&
                !client_flags->get_bad) {
                // If Data are not usable, flag the client
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, DATA_STATUS_BAD, "Data Status is BAD ... Data are Not Usable!");

                DATA_BLOCK* data_block = getIdamDataBlock(data_block_idx);
                if (data_block->errcode == 0) {
                    // Don't over-rule a server side error
                    data_block->errcode = DATA_STATUS_BAD;
                    strcpy(data_block->error_msg, "Data Status is BAD ... Data are Not Usable!");
                }
            }
        }

        //------------------------------------------------------------------------------
        // Concatenate Error Message Stacks & Write to the Error Log

        concatUdaError(&server_block.idamerrorstack);
        closeUdaError();
        udaErrorLog(client_block, *request_block, &server_block.idamerrorstack);

        //------------------------------------------------------------------------------
        // Copy Most Significant Error Stack Message to the Data Block if a Handle was Issued

        for (auto data_block_idx : data_block_indices) {
            DATA_BLOCK* data_block = getIdamDataBlock(data_block_idx);

            if (data_block->errcode == 0 && server_block.idamerrorstack.nerrors > 0) {
                data_block->errcode = getIdamServerErrorStackRecordCode(0);
                strcpy(data_block->error_msg, getIdamServerErrorStackRecordMsg(0));
            }
        }

        //------------------------------------------------------------------------------
        // Normal Exit: Return to Client

        std::copy(data_block_indices.begin(), data_block_indices.end(), indices);
        
        // reset the timer if only idle time is considered for server timeout instead of total lifetime
        if (client_flags->flags & CLIENTFLAG_IDLE_TIMEOUT) {
            time(&tv_server_start);
        }
        return 0;

        //------------------------------------------------------------------------------
        // Abnormal Exit: Return to Client

    } else {
        UDA_LOG(UDA_LOG_DEBUG, "Returning Error %d\n", err);

        if (err != 0 && !serverside) {
            closedown(ClosedownType::CLOSE_SOCKETS, nullptr, client_input, client_output, &reopen_logs);
        }

        concatUdaError(&server_block.idamerrorstack);
        closeUdaError();
        udaErrorLog(client_block, *request_block, &server_block.idamerrorstack);

        if (err == 0) {
            return ERROR_CONDITION_UNKNOWN;
        }

        return -abs(err);                       // Abnormal Exit
    }
}

#else       // <========================== End of Client Server Code Only (not FATCLIENT)

//------------------------------------------------------------------------------
// If an error has occured: Close all File Handles, Streams, sockets and Free Heap Memory

//rc = fflush(nullptr); // save anything ... the user might not follow correct procedure!

    if (data_received) {
        if (err != 0) {
            closedown(ClosedownType::CLOSE_SOCKETS, &socket_list, client_input, client_output, &reopen_logs);
        }

        for (auto data_block_idx : data_block_indices) {
            if (err == 0 && (getIdamDataStatus(data_block_idx) == MIN_STATUS) && !client_flags->get_bad) {
                // If Data are not usable, flag the client
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, DATA_STATUS_BAD, "Data Status is BAD ... Data are Not Usable!");

                DATA_BLOCK* data_block = getIdamDataBlock(data_block_idx);
                if (data_block->errcode == 0) {
                    // Don't over-rule a server side error
                    data_block->errcode = DATA_STATUS_BAD;
                    strcpy(data_block->error_msg, "Data Status is BAD ... Data are Not Usable!");
                }
            }
        }

        for (auto data_block_idx : data_block_indices) {
            DATA_BLOCK* data_block = getIdamDataBlock(data_block_idx);

            if (err != 0 && data_block->errcode == 0) {
                addIdamError(UDA_CODE_ERROR_TYPE, __func__, err, "Unknown Error");
                data_block->errcode = err;
            }
        }

        //------------------------------------------------------------------------------
        // Concatenate Error Message Stacks & Write to the Error Log

        concatUdaError(&server_block.idamerrorstack);
        closeUdaError();

        udaErrorLog(client_block, *request_block, &server_block.idamerrorstack);

        //------------------------------------------------------------------------------
        // Copy Most Significant Error Stack Message to the Data Block if a Handle was Issued

        for (auto data_block_idx : data_block_indices) {
            DATA_BLOCK* data_block = getIdamDataBlock(data_block_idx);

            if (data_block->errcode == 0 && server_block.idamerrorstack.nerrors > 0) {
                data_block->errcode = getIdamServerErrorStackRecordCode(0);
                strcpy(data_block->error_msg, getIdamServerErrorStackRecordMsg(0));
            }
        }

        //------------------------------------------------------------------------------
        // Normal Exit: Return to Client

        std::copy(data_block_indices.begin(), data_block_indices.end(), indices);
        return 0;

        //------------------------------------------------------------------------------
        // Abnormal Exit: Return to Client

    } else {

        UDA_LOG(UDA_LOG_DEBUG, "Returning Error %d\n", err);

        if (err != 0) {
            closedown(ClosedownType::CLOSE_SOCKETS, &socket_list, client_input, client_output, &reopen_logs);
        }

        concatUdaError(&server_block.idamerrorstack);
        udaErrorLog(client_block, *request_block, &server_block.idamerrorstack);

        if (err == 0) {
            return ERROR_CONDITION_UNKNOWN;
        }

        return -abs(err);                       // Abnormal Exit
    }
}

#endif      // <========================== End of FatClient Code Only

int idamClient(REQUEST_BLOCK* request_block, int* indices)
{
    return idamClient(request_block, indices, nullptr);
}

#ifndef FATCLIENT
int idamClientBatch(REQUEST_BLOCK* request_block, int* handles, bool collect, int* failed_index)
{
    BatchCall batch;
    batch.collect = collect;
    const int rc = idamClient(request_block, handles, &batch);
    // A cancel belongs to the whole call, whatever had been read of the reply when it came
    *failed_index = rc == UDA_REQUEST_CANCELLED ? -1 : batch.failed_index;
    return rc;
}
#endif

void udaFree(int handle)
{

    // Free Heap Memory (Not the Data Blocks themselves: These will be re-used.)

    char* cptr;

    DATA_BLOCK* data_block = getIdamDataBlock(handle);

    if (data_block == nullptr) { return; }

    // Free Hierarchical structured data first

    switch (data_block->opaque_type) {
        case UDA_OPAQUE_TYPE_XML_DOCUMENT: {
            if (data_block->opaque_block != nullptr) {
                free(data_block->opaque_block);
            }

            data_block->opaque_count = 0;
            data_block->opaque_block = nullptr;
            data_block->opaque_type = UDA_OPAQUE_TYPE_UNKNOWN;
            break;
        }

        case UDA_OPAQUE_TYPE_STRUCTURES: {
            if (data_block->opaque_block != nullptr) {
                auto general_block = (GENERAL_BLOCK*)data_block->opaque_block;

                if (general_block->userdefinedtypelist != nullptr) {
#ifndef FATCLIENT
                    if (g_user_defined_type_list == general_block->userdefinedtypelist) {  // Is this the current setting?
                        freeUserDefinedTypeList(g_user_defined_type_list);
                        free(g_user_defined_type_list);
                        g_user_defined_type_list = nullptr;
                    } else {
                        freeUserDefinedTypeList(general_block->userdefinedtypelist);
                        free(general_block->userdefinedtypelist);
                    }
#else
                    freeUserDefinedTypeList(general_block->userdefinedtypelist);
                    free(general_block->userdefinedtypelist);
#endif
                }

                if (general_block->logmalloclist != nullptr) {
#ifndef FATCLIENT
                    if (g_log_malloc_list == general_block->logmalloclist) {
                        freeMallocLogList(g_log_malloc_list);
                        free(g_log_malloc_list);
                        g_log_malloc_list = nullptr;
                    } else {
                        freeMallocLogList(general_block->logmalloclist);
                        free(general_block->logmalloclist);
                    }
#else
                    freeMallocLogList(general_block->logmalloclist);
                    free(general_block->logmalloclist);
#endif
                }

#ifndef FATCLIENT
                if (general_block->userdefinedtype != nullptr) {
                    freeUserDefinedType(general_block->userdefinedtype);
                    free(general_block->userdefinedtype);
                }

                releaseLastMallocIndexValue(&general_block->lastMallocIndex);
                free(general_block);
#endif
            }

            data_block->opaque_block = nullptr;
            data_block->data_type = UDA_TYPE_UNKNOWN;
            data_block->opaque_count = 0;
            data_block->opaque_type = UDA_OPAQUE_TYPE_UNKNOWN;
            data_block->data = nullptr;

            break;
        }

        case UDA_OPAQUE_TYPE_XDRFILE:
        case UDA_OPAQUE_TYPE_XDROBJECT: {
            if (data_block->opaque_block != nullptr) {
                free(data_block->opaque_block);
            }

            data_block->opaque_block = nullptr;
            data_block->data_type = UDA_TYPE_UNKNOWN;
            data_block->opaque_count = 0;
            data_block->opaque_type = UDA_OPAQUE_TYPE_UNKNOWN;
            data_block->data = nullptr;

            break;
        }

        default:
            break;
    }

    const int rank = static_cast<int>(data_block->rank);
    DIMS* ddims = data_block->dims;

    if ((cptr = data_block->data) != nullptr) {
        free(cptr);
        data_block->data = nullptr;    // Prevent another Free
    }

    if ((cptr = data_block->errhi) != nullptr) {
        free(cptr);
        data_block->errhi = nullptr;
    }

    if ((cptr = data_block->errlo) != nullptr) {
        free(cptr);
        data_block->errlo = nullptr;
    }

    if ((cptr = data_block->synthetic) != nullptr) {
        free(cptr);
        data_block->synthetic = nullptr;
    }

    if (data_block->data_system != nullptr) {
        free(data_block->data_system);
        data_block->data_system = nullptr;
    }

    if (data_block->system_config != nullptr) {
        free(data_block->system_config);
        data_block->system_config = nullptr;
    }

    if (data_block->data_source != nullptr) {
        free(data_block->data_source);
        data_block->data_source = nullptr;
    }

    if (data_block->signal_rec != nullptr) {
        free(data_block->signal_rec);
        data_block->signal_rec = nullptr;
    }

    if (data_block->signal_desc != nullptr) {
        free(data_block->signal_desc);
        data_block->signal_desc = nullptr;
    }

    if (ddims != nullptr && rank > 0) {
        for (int i = 0; i < rank; i++) {
            if ((cptr = data_block->dims[i].dim) != nullptr) {
                free(cptr);
            }

            if ((cptr = data_block->dims[i].synthetic) != nullptr) {
                free(cptr);
            }

            if ((cptr = data_block->dims[i].errhi) != nullptr) {
                free(cptr);
            }

            if ((cptr = data_block->dims[i].errlo) != nullptr) {
                free(cptr);
            }

            data_block->dims[i].dim = nullptr;    // Prevent another Free
            data_block->dims[i].synthetic = nullptr;
            data_block->dims[i].errhi = nullptr;
            data_block->dims[i].errlo = nullptr;

            if ((cptr = (char*)data_block->dims[i].sams) != nullptr) {
                free(cptr);
            }

            if ((cptr = data_block->dims[i].offs) != nullptr) {
                free(cptr);
            }

            if ((cptr = data_block->dims[i].ints) != nullptr) {
                free(cptr);
            }

            data_block->dims[i].sams = nullptr;
            data_block->dims[i].offs = nullptr;
            data_block->dims[i].ints = nullptr;
        }

        free(ddims);
        data_block->dims = nullptr;    // Prevent another Free
    }

    // closeIdamError(&server_block.idamerrorstack);
    initDataBlock(data_block);
    data_block->handle = -1;        // Flag this as ready for re-use
}

void udaFreeAll()
{
    // Free All Heap Memory
#ifndef FATCLIENT
    int protocol_id;
#endif

#ifndef NOLIBMEMCACHED
    // Free Cache connection object
    uda::cache::free_cache();
#endif

    acc_freeDataBlocks();

#ifndef FATCLIENT
    g_user_defined_type_list = nullptr;              // malloc'd within protocolXML
    g_log_malloc_list = nullptr;
#endif

    closeUdaError();

#ifndef FATCLIENT // <========================== Client Server Code Only

    // After each data request, the server waits for the CLIENT_BLOCK to be sent.
    // When the client application closes, the socket is closed and the server terminates with a Protocol Error
    // meaning the expected data structure was not received. This error is written to the server log.
    // To avoid this, we can send a CLIENT_BLOCK with a CLOSEDOWN instruction.

    if (connectionOpen()) {
        client_block.timeout = 0;                             // Surrogate CLOSEDOWN instruction
        client_block.clientFlags = client_block.clientFlags | CLIENTFLAG_CLOSEDOWN;   // Direct CLOSEDOWN instruction
        protocol_id = UDA_PROTOCOL_CLIENT_BLOCK;
		ENVIRONMENT *environment = getIdamClientEnvironment();
        protocol2(*g_client_output, protocol_id, XDR_SEND, nullptr, g_log_malloc_list, g_user_defined_type_list, &client_block,
                  environment->protocol_version, g_log_struct_list, *udaPrivateFlags(), UDA_MALLOC_SOURCE_NONE);
        xdrrec_endofrecord(*g_client_output, 1);
    }

#endif // <========================== End of Client Server Code Only

    bool reopen_logs = false;

#ifndef FATCLIENT
    // Close the Socket, XDR Streams and All Files
    // The XDR stream pointers are only set once a request has been made: a client that never made one (or whose
    // first connection attempt failed before it) has nothing to close
    closedown(ClosedownType::CLOSE_ALL, nullptr, g_client_input != nullptr ? *g_client_input : nullptr,
              g_client_output != nullptr ? *g_client_output : nullptr, &reopen_logs);
#else
    closedown(ClosedownType::CLOSE_ALL, nullptr, nullptr, nullptr, &reopen_logs);
#endif
}

SERVER_BLOCK getIdamThreadServerBlock()
{
    return server_block;
}

CLIENT_BLOCK getIdamThreadClientBlock()
{
    return client_block;
}

void putIdamThreadServerBlock(SERVER_BLOCK* str)
{
    server_block = *str;
}

void putIdamThreadClientBlock(CLIENT_BLOCK* str)
{
    client_block = *str;
}

CLIENT_BLOCK udaSaveProperties()
{    
    // save current state of properties for future rollback
    CLIENT_BLOCK cb = client_block;      // Copy of Global Structure (maybe not initialised! i.e. idam API not called)
    CLIENT_FLAGS* client_flags = udaClientFlags();
    cb.get_datadble = client_flags->get_datadble;      // Copy individual properties only
    cb.get_dimdble = client_flags->get_dimdble;
    cb.get_timedble = client_flags->get_timedble;
    cb.get_bad = client_flags->get_bad;
    cb.get_meta = client_flags->get_meta;
    cb.get_asis = client_flags->get_asis;
    cb.get_uncal = client_flags->get_uncal;
    cb.get_notoff = client_flags->get_notoff;
    cb.get_scalar = client_flags->get_scalar;
    cb.get_bytes = client_flags->get_bytes;
    cb.get_nodimdata = client_flags->get_nodimdata;
    cb.clientFlags = client_flags->flags;
    cb.compressDim = client_flags->no_dim_compression ? 0 : COMPRESS_DIM;
    cb.timeout = client_flags->user_timeout;
    cb.altRank = client_flags->alt_rank;
    return cb;
}

/**
 * Restore the properties saved by udaSaveProperties(). The compression setting is taken from cb.compressDim, so a
 * zeroed block (for example an unset CLIENT_BLOCK) switches noDimCompression on.
 */
void udaRestoreProperties(CLIENT_BLOCK cb)
{         
    // Restore Properties to a prior saved state
    client_block.get_datadble = cb.get_datadble;     // Overwrite Individual Global Structure Components
    client_block.get_dimdble = cb.get_dimdble;
    client_block.get_timedble = cb.get_timedble;
    client_block.get_bad = cb.get_bad;
    client_block.get_meta = cb.get_meta;
    client_block.get_asis = cb.get_asis;
    client_block.get_uncal = cb.get_uncal;
    client_block.get_notoff = cb.get_notoff;
    client_block.get_scalar = cb.get_scalar;
    client_block.get_bytes = cb.get_bytes;
    client_block.clientFlags = cb.clientFlags;
    client_block.compressDim = cb.compressDim;
    client_block.altRank = cb.altRank;

    CLIENT_FLAGS* client_flags = udaClientFlags();
    client_flags->get_datadble = client_block.get_datadble;
    client_flags->get_dimdble = client_block.get_dimdble;
    client_flags->get_timedble = client_block.get_timedble;
    client_flags->get_bad = client_block.get_bad;
    client_flags->get_meta = client_block.get_meta;
    client_flags->get_asis = client_block.get_asis;
    client_flags->get_uncal = client_block.get_uncal;
    client_flags->get_notoff = client_block.get_notoff;
    client_flags->get_scalar = client_block.get_scalar;
    client_flags->get_bytes = client_block.get_bytes;
    client_flags->get_nodimdata = client_block.get_nodimdata;
    client_flags->flags = client_block.clientFlags;
    client_flags->no_dim_compression = client_block.compressDim == 0;
    client_flags->alt_rank = client_block.altRank;
}

//! get the UDA client study DOI
/**
* @return the DOI
*/
const char* getIdamClientDOI()
{
    return client_block.DOI;
}

//! put the UDA client study DOI
/**
* @assign the DOI
*/
void putIdamClientDOI(char* doi)
{
    strcpy(client_block.DOI, doi);
}

//! get the UDA server configuration DOI
/**
* @return the DOI
*/
const char* getIdamServerDOI()
{
    return server_block.DOI;
}

//! get the UDA client OS Name
/**
* @return the OS name
*/
const char* getIdamClientOSName()
{
    return client_block.OSName;
}

//! put the UDA client OS Name
/**
* @assign the OS name
*/
void putIdamClientOSName(char* os)
{
    strcpy(client_block.OSName, os);
}

//! get the UDA server environment OS Name
/**
* @return the OS name
*/
const char* getIdamServerOSName()
{
    return server_block.OSName;
}

//! the UDA client library verion number
/**
* @return the verion number
*/
int getIdamClientVersion()
{
    return client_version;              // Client Library Version
}

//! the UDA server verion number
/**
* @return the verion number
*/
int getIdamServerVersion()
{
    return server_block.version;           // Server Version
}

//! the UDA server error code returned
/**
* @return the error code
*/
int getIdamServerErrorCode()
{
    return server_block.error;             // Server Error Code
}

//! the UDA server error message returned
/**
* @return the error message
*/
const char* getIdamServerErrorMsg()
{
    return server_block.msg;               // Server Error Message
}

//! the number of UDA server error message records returned in the error stack
/**
* @return the number of records
*/
int getIdamServerErrorStackSize()
{
    return static_cast<int>(server_block.idamerrorstack.nerrors);     // Server Error Stack Size (No.Records)
}

//! the Type of server error of a specific server error record
/**
* @param record the error stack record number
* @return the type id
*/
int getIdamServerErrorStackRecordType(int record)
{
    if (record < 0 || (unsigned int)record >= server_block.idamerrorstack.nerrors) {
        return 0;
    }
    return server_block.idamerrorstack.idamerror[record].type;  // Server Error Stack Record Type
}

//! the Error code of a specific server error record
/**
* @param record the error stack record number
* @return the error code
*/
int getIdamServerErrorStackRecordCode(int record)
{
    if (record < 0 || (unsigned int)record >= server_block.idamerrorstack.nerrors) {
        return 0;
    }
    return server_block.idamerrorstack.idamerror[record].code;  // Server Error Stack Record Code
}

//! the Server error Location name of a specific error record
/**
* @param record the error stack record number
* @return the location name
*/
const char* getIdamServerErrorStackRecordLocation(int record)
{
    if (record < 0 || (unsigned int)record >= server_block.idamerrorstack.nerrors) {
        return nullptr;
    }
    return server_block.idamerrorstack.idamerror[record].location; // Server Error Stack Record Location
}

//! the Server error message of a specific error record
/**
* @param record the error stack record number
* @return the error message
*/
const char* getIdamServerErrorStackRecordMsg(int record)
{
    UDA_LOG(UDA_LOG_DEBUG, "record %d\n", record);
    UDA_LOG(UDA_LOG_DEBUG, "count  %d\n", server_block.idamerrorstack.nerrors);
    if (record < 0 || (unsigned int)record >= server_block.idamerrorstack.nerrors) {
        return nullptr;
    }
    return server_block.idamerrorstack.idamerror[record].msg;   // Server Error Stack Record Message
}

//! Return the Server error message stack data structure
/**
@return  the error message stack data structure
*/
UDA_ERROR_STACK* getUdaServerErrorStack()
{
    return &server_block.idamerrorstack;         // Server Error Stack Structure
}
