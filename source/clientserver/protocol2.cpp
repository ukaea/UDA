/*---------------------------------------------------------------
* Client - Server Conversation Protocol
*
* Args:    xdrs        XDR Stream
*
*    protocol_id    Client/Server Conversation item: Data Exchange context
*    direction    Send (0) or Receive (1) or Free (2)
*    token        current error condition or next protocol or .... exchange token
*
*    str        Information Structure depending on the protocol id ....
*
*    2    data_block    Data read from the external Source or Data to be written
*                to an external source
*    4    data_system    Database Data_Dystem table record
*    5    system_config    Database System_Config table record
*    6    data_source    Database Data_Source table record
*    7    signal        Database Signal table record
*    8    signal_desc    Database Signal_Desc table record
*
* Returns: error code if failure, otherwise 0
*
*--------------------------------------------------------------*/

#include "protocol.h"

#include <cstdlib>
#include <utility>

#include <logging/logging.h>
#include <clientserver/udaTypes.h>

#include "allocData.h"
#include "compressDimInternal.h"
#include "printStructs.h"
#include <structures/xdrReceiveChecks.h>
#include "xdrlib.h"
#include "initStructs.h"
#include "nativeLong.h"
#include "protocolXML2.h"

#ifdef HIERARCHICAL_DATA
#  include "idamclientserverxml.h"    // legacy
#endif

#include "protocolXML2Put.h"
#include "udaErrors.h"
#include "errorLog.h"
#include "errorParams.h"

static int handle_request_block(XDR* xdrs, int direction, const void* str, int protocolVersion);
static int handle_data_block(XDR* xdrs, int direction, const void* str, int protocolVersion);
int sendBatchFailureIndex(XDR* xdrs, int index)
{
    return xdr_int(xdrs, &index) ? 0 : UDA_PROTOCOL_ERROR_7;
}

int sendBatchMetadataSlot(XDR* xdrs, bool present, const MetadataBlock* metadata, LOGMALLOCLIST* logmalloclist,
                          USERDEFINEDTYPELIST* userdefinedtypelist, int protocol_version,
                          LOGSTRUCTLIST* log_struct_list, int malloc_source)
{
    bool_t flag = present ? TRUE : FALSE;
    if (!xdr_bool(xdrs, &flag)) {
        UDA_THROW_ERROR(UDA_PROTOCOL_ERROR_8, "Error sending metadata presence");
    }
    if (!present) {
        return 0;
    }
    // The XDR encoders take mutable pointers for both directions
    const std::pair<int, const void*> records[] = {
        {UDA_PROTOCOL_DATA_SYSTEM, &metadata->data_system},   {UDA_PROTOCOL_SYSTEM_CONFIG, &metadata->system_config},
        {UDA_PROTOCOL_DATA_SOURCE, &metadata->data_source},   {UDA_PROTOCOL_SIGNAL, &metadata->signal_rec},
        {UDA_PROTOCOL_SIGNAL_DESC, &metadata->signal_desc},
    };
    for (const auto& [protocol_id, record] : records) {
        int err = protocol2(xdrs, protocol_id, XDR_SEND, nullptr, logmalloclist, userdefinedtypelist,
                            const_cast<void*>(record), protocol_version, log_struct_list, 0, malloc_source);
        if (err != 0) {
            UDA_THROW_ERROR(err, "Error sending the metadata of a batch result");
        }
    }
    return 0;
}

int sendBatchMetadata(XDR* xdrs, const DataBlockList* blocks, const MetadataBlock* metadata,
                      LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist, int protocol_version,
                      LOGSTRUCTLIST* log_struct_list, int malloc_source)
{
    for (int i = 0; i < blocks->count; ++i) {
        int err = sendBatchMetadataSlot(xdrs, blocks->data[i].errcode == 0, &metadata[i], logmalloclist,
                                        userdefinedtypelist, protocol_version, log_struct_list, malloc_source);
        if (err != 0) {
            return err;
        }
    }
    return 0;
}

static int handle_data_block_list(XDR* xdrs, int direction, const void* str, int protocolVersion);
static int handle_putdata_block_list(XDR* xdrs, int direction, int* token, LOGMALLOCLIST* logmalloclist,
                                     USERDEFINEDTYPELIST* userdefinedtypelist, const void* str, int protocolVersion,
                                     LOGSTRUCTLIST* log_struct_list, unsigned int private_flags, int malloc_source);
static int handle_next_protocol(XDR* xdrs, int direction, int* token);
static int handle_data_system(XDR* xdrs, int direction, const void* str);
static int handle_system_config(XDR* xdrs, int direction, const void* str);
static int handle_data_source(XDR* xdrs, int direction, const void* str);
static int handle_signal(XDR* xdrs, int direction, const void* str);
static int handle_signal_desc(XDR* xdrs, int direction, const void* str);
static int handle_client_block(XDR* xdrs, int direction, const void* str, int protocolVersion);
static int handle_server_block(XDR* xdrs, int direction, const void* str, int protocolVersion, int *serverVersion);
static int handle_dataobject(XDR* xdrs, int direction, const void* str);
static int handle_dataobject_file(int direction, const void* str);

#ifdef SECURITYENABLED
static int handle_security_block(XDR* xdrs, int direction, const void* str);
#endif

int protocol2_serv(XDR* xdrs, int protocol_id, int direction, int* token, LOGMALLOCLIST* logmalloclist,
              USERDEFINEDTYPELIST* userdefinedtypelist, void* str, int protocolVersion, LOGSTRUCTLIST* log_struct_list,
              unsigned int private_flags, int malloc_source, int *serverVersion)
{
	int err = 0;

    switch (protocol_id) {
		case UDA_PROTOCOL_SERVER_BLOCK:
            err = handle_server_block(xdrs, direction, str, protocolVersion,serverVersion);
            break;
        default:
			UDA_LOG(UDA_LOG_DEBUG, "Call to protocol2_serv is only for protocol_id == UDA_PROTOCOL_SERVER_BLOCK\n");
			err=UDA_PROTOCOL_ERROR_1093;
    }

    return err;

}

int protocol2(XDR* xdrs, int protocol_id, int direction, int* token, LOGMALLOCLIST* logmalloclist,
              USERDEFINEDTYPELIST* userdefinedtypelist, void* str, int protocolVersion, LOGSTRUCTLIST* log_struct_list,
              unsigned int private_flags, int malloc_source)
{
    int err = 0;

    switch (protocol_id) {
        case UDA_PROTOCOL_REQUEST_BLOCK:
            err = handle_request_block(xdrs, direction, str, protocolVersion);
            break;
        case UDA_PROTOCOL_DATA_BLOCK_LIST:
            err = handle_data_block_list(xdrs, direction, str, protocolVersion);
            break;
        case UDA_PROTOCOL_PUTDATA_BLOCK_LIST:
            err = handle_putdata_block_list(xdrs, direction, token, logmalloclist, userdefinedtypelist, str,
                                            protocolVersion, log_struct_list, private_flags, malloc_source);
            break;
        case UDA_PROTOCOL_NEXT_PROTOCOL:
            err = handle_next_protocol(xdrs, direction, token);
            break;
        case UDA_PROTOCOL_DATA_SYSTEM:
            err = handle_data_system(xdrs, direction, str);
            break;
        case UDA_PROTOCOL_SYSTEM_CONFIG:
            err = handle_system_config(xdrs, direction, str);
            break;
        case UDA_PROTOCOL_DATA_SOURCE:
            err = handle_data_source(xdrs, direction, str);
            break;
        case UDA_PROTOCOL_SIGNAL:
            err = handle_signal(xdrs, direction, str);
            break;
        case UDA_PROTOCOL_SIGNAL_DESC:
            err = handle_signal_desc(xdrs, direction, str);
            break;
#ifdef SECURITYENABLED
        case UDA_PROTOCOL_SECURITY_BLOCK:
            err = handle_security_block(xdrs, direction, str);
            break;
#endif
        case UDA_PROTOCOL_CLIENT_BLOCK:
            err = handle_client_block(xdrs, direction, str, protocolVersion);
            break;
        case UDA_PROTOCOL_SERVER_BLOCK:
			if (direction == XDR_RECEIVE) {
				UDA_LOG(UDA_LOG_DEBUG, "Call to protocol2 with protocol_id == UDA_PROTOCOL_SERVER_BLOCK and direction == XDR_RECEIVE is forbidden. Use protocol2_serv instead\n");
            	err=UDA_PROTOCOL_ERROR_1093;
			}
			else {
            	err = handle_server_block(xdrs, direction, str, protocolVersion,NULL);
			}
            break;
        case UDA_PROTOCOL_DATAOBJECT:
            err = handle_dataobject(xdrs, direction, str);
            break;
        case UDA_PROTOCOL_DATAOBJECT_FILE:
            err = handle_dataobject_file(direction, str);

            break;
        default:
            if (protocol_id > UDA_PROTOCOL_OPAQUE_START && protocol_id < UDA_PROTOCOL_OPAQUE_STOP) {
                err = protocolXML2(xdrs, protocol_id, direction, token, logmalloclist, userdefinedtypelist, str,
                                   protocolVersion, log_struct_list, private_flags, malloc_source);
            }
    }

    return err;
}

#ifdef SECURITYENABLED
static int handle_security_block(XDR* xdrs, int direction, const void* str)
{
    int err = 0;
    CLIENT_BLOCK* client_block = (CLIENT_BLOCK*)str;
    SECURITY_BLOCK* security_block = &(client_block->securityBlock);

    switch (direction) {
        case XDR_RECEIVE:
            if (!xdr_securityBlock1(xdrs, security_block)) {
                err = UDA_PROTOCOL_ERROR_23;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_securityBlock1(xdrs, security_block)) {
                err = UDA_PROTOCOL_ERROR_23;
                break;
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }

    // Allocate heap

    if (security_block->client_ciphertextLength > 0) {
        security_block->client_ciphertext = (unsigned char*)malloc(
                security_block->client_ciphertextLength * sizeof(unsigned char));
    }
    if (security_block->client2_ciphertextLength > 0) {
        security_block->client2_ciphertext = (unsigned char*)malloc(
                security_block->client2_ciphertextLength * sizeof(unsigned char));
    }
    if (security_block->server_ciphertextLength > 0) {
        security_block->server_ciphertext = (unsigned char*)malloc(
                security_block->server_ciphertextLength * sizeof(unsigned char));
    }
    if (security_block->client_X509Length > 0) {
        security_block->client_X509 = (unsigned char*)malloc(
                security_block->client_X509Length * sizeof(unsigned char));
    }
    if (security_block->client2_X509Length > 0) {
        security_block->client2_X509 = (unsigned char*)malloc(
                security_block->client2_X509Length * sizeof(unsigned char));
    }

    switch (direction) {
        case XDR_RECEIVE:
            if (!xdr_securityBlock2(xdrs, security_block)) {
                err = UDA_PROTOCOL_ERROR_24;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_securityBlock2(xdrs, security_block)) {
                err = UDA_PROTOCOL_ERROR_24;
                break;
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}
#endif // SECURITYENABLED

static int handle_dataobject_file(int direction, const void* str)
{
    int err = 0;

    switch (direction) {
        case XDR_RECEIVE:
            break;

        case XDR_SEND:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }

    return err;
}

static int handle_dataobject(XDR* xdrs, int direction, const void* str)
{
    int err = 0;
    auto data_object = (DATA_OBJECT*)str;

    switch (direction) {
        case XDR_RECEIVE:
            if (!xdr_data_object1(xdrs, data_object)) {    // Storage requirements
                err = UDA_PROTOCOL_ERROR_22;
                break;
            }
            if (data_object->objectSize > 0) {
                data_object->object = (char*)malloc(data_object->objectSize * sizeof(char));
            }
            if (data_object->hashLength > 0) {
                data_object->md = (char*)malloc(data_object->hashLength * sizeof(char));
            }
            if ((data_object->objectSize > 0 && data_object->object == nullptr) ||
                (data_object->hashLength > 0 && data_object->md == nullptr)) {
                err = UDA_PROTOCOL_ERROR_22;
                break;
            }
            if (!xdr_data_object2(xdrs, data_object)) {
                err = UDA_PROTOCOL_ERROR_22;
                break;
            }
            break;

        case XDR_SEND:

            if (!xdr_data_object1(xdrs, data_object)) {
                err = UDA_PROTOCOL_ERROR_22;
                break;
            }
            if (!xdr_data_object2(xdrs, data_object)) {
                err = UDA_PROTOCOL_ERROR_22;
                break;
            }
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_server_block(XDR* xdrs, int direction, const void* str, int protocolVersion, int *serverVersion)
{
    int err = 0;
    auto server_block = (SERVER_BLOCK*)str;

    switch (direction) {
        case XDR_RECEIVE:
            closeUdaError();    // Free Heap associated with Previous Data Access

            if (!xdr_server1(xdrs, server_block, protocolVersion, serverVersion)) {
                err = UDA_PROTOCOL_ERROR_22;
                break;
            }

            if (server_block->idamerrorstack.nerrors > 0) {    // No Data to Receive?

                initErrorRecords(&server_block->idamerrorstack);

                if (!xdr_server2(xdrs, server_block)) {
                    err = UDA_PROTOCOL_ERROR_22;
                    break;
                }
            }

            break;

        case XDR_SEND:
            if (!xdr_server1(xdrs, server_block, protocolVersion,serverVersion)) {
                err = UDA_PROTOCOL_ERROR_22;
                break;
            }

            if (server_block->idamerrorstack.nerrors > 0) {        // No Data to Send?
                if (!xdr_server2(xdrs, server_block)) {
                    err = UDA_PROTOCOL_ERROR_22;
                    break;
                }
            }

            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_client_block(XDR* xdrs, int direction, const void* str, int protocolVersion)
{
    int err = 0;
    auto client_block = (CLIENT_BLOCK*)str;

    switch (direction) {
        case XDR_RECEIVE:
            if (!xdr_client(xdrs, client_block, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_20;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_client(xdrs, client_block, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_20;
                break;
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_signal_desc(XDR* xdrs, int direction, const void* str)
{
    int err = 0;
    auto signal_desc = (SIGNAL_DESC*)str;

    switch (direction) {
        case XDR_RECEIVE:
            if (!xdr_signal_desc(xdrs, signal_desc)) {
                err = UDA_PROTOCOL_ERROR_18;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_signal_desc(xdrs, signal_desc)) {
                err = UDA_PROTOCOL_ERROR_18;
                break;
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_signal(XDR* xdrs, int direction, const void* str)
{
    int err = 0;
    auto signal = (SIGNAL*)str;

    switch (direction) {
        case XDR_RECEIVE:
            if (!xdr_signal(xdrs, signal)) {
                err = UDA_PROTOCOL_ERROR_16;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_signal(xdrs, signal)) {
                err = UDA_PROTOCOL_ERROR_16;
                break;
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_data_source(XDR* xdrs, int direction, const void* str)
{
    int err = 0;
    auto data_source = (DATA_SOURCE*)str;

    switch (direction) {

        case XDR_RECEIVE:
            if (!xdr_data_source(xdrs, data_source)) {
                err = UDA_PROTOCOL_ERROR_14;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_data_source(xdrs, data_source)) {
                err = UDA_PROTOCOL_ERROR_14;
                break;
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_system_config(XDR* xdrs, int direction, const void* str)
{
    int err = 0;
    auto system_config = (SYSTEM_CONFIG*)str;

    switch (direction) {
        case XDR_RECEIVE:
            if (!xdr_system_config(xdrs, system_config)) {
                err = UDA_PROTOCOL_ERROR_12;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_system_config(xdrs, system_config)) {
                err = UDA_PROTOCOL_ERROR_12;
                break;
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_data_system(XDR* xdrs, int direction, const void* str)
{
    int err = 0;
    auto data_system = (DATA_SYSTEM*)str;

    switch (direction) {
        case XDR_RECEIVE:
            if (!xdr_data_system(xdrs, data_system)) {
                err = UDA_PROTOCOL_ERROR_10;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_data_system(xdrs, data_system)) {
                err = UDA_PROTOCOL_ERROR_10;
                break;
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_next_protocol(XDR* xdrs, int direction, int* token)
{
    int err = 0;
    switch (direction) {
        case XDR_RECEIVE:                    // From Client to Server
            if (!xdrrec_skiprecord(xdrs)) {
                err = UDA_PROTOCOL_ERROR_5;
                break;
            }
            if (!xdr_int(xdrs, token)) {
                err = UDA_PROTOCOL_ERROR_9;
                break;
            }
            break;

        case XDR_SEND:
            if (!xdr_int(xdrs, token)) {
                err = UDA_PROTOCOL_ERROR_9;
                break;
            }
            if (!xdrrec_endofrecord(xdrs, 1)) {
                err = UDA_PROTOCOL_ERROR_7;
                break;
            }
            break;

        case XDR_FREE:
            err = UDA_PROTOCOL_ERROR_3;
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_putdata_block_list(XDR* xdrs, int direction, int* token, LOGMALLOCLIST* logmalloclist,
                                     USERDEFINEDTYPELIST* userdefinedtypelist, const void* str, int protocolVersion,
                                     LOGSTRUCTLIST* log_struct_list, unsigned int private_flags, int malloc_source)
{
    int err = 0;
    bool ambiguous = false;
    auto putDataBlockList = (PUTDATA_BLOCK_LIST*)str;

    switch (direction) {

        case XDR_RECEIVE: {
            unsigned int blockCount = 0;

            if (!xdr_u_int(xdrs, &blockCount)) {
                err = UDA_PROTOCOL_ERROR_61;
                break;
            }

            UDA_LOG(UDA_LOG_DEBUG, "receive: putDataBlockList Count: %d\n", blockCount);

            for (unsigned int i = 0; i < blockCount; i++) {
                // Fetch multiple put blocks

                PUTDATA_BLOCK putData;
                initIdamPutDataBlock(&putData);

                if (!xdr_putdata_block1(xdrs, &putData)) {
                    err = UDA_PROTOCOL_ERROR_61;
                    UDA_LOG(UDA_LOG_DEBUG, "xdr_putdata_block1 Error (61)\n");
                    break;
                }

                if (protocolVersionTypeTest(protocolVersion, putData.data_type)) {
                    err = UDA_PROTOCOL_ERROR_9999;
                    break;
                }

                if (putData.count > 0 || putData.blockNameLength > 0) {    // Some data to receive?

                    if ((err = allocPutData(&putData)) != 0) break;    // Allocate Heap Memory

                    if (!xdr_putdata_block2(xdrs, &putData)) {    // Fetch data
                        err = UDA_PROTOCOL_ERROR_62;
                        break;
                    }
                }

                if (putData.data_type == UDA_TYPE_COMPOUND && putData.opaque_type == UDA_OPAQUE_TYPE_STRUCTURES) {
                    // Structured Data

                    // Create a temporary DATA_BLOCK as the function's argument with structured data

                    // logmalloc list is automatically generated
                    // userdefinedtypelist is passed from the client
                    // NTREE is automatically generated

                    auto data_block = (DATA_BLOCK*)malloc(sizeof(DATA_BLOCK));

                    // *** Add to malloclog and test to ensure it is freed after use ***

                    initDataBlock(data_block);
                    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
                    data_block->data_n = (int)putData.count;            // This number (also rank and shape)
                    data_block->opaque_block = putData.opaque_block;    // User Defined Type

                    int protocol_id = UDA_PROTOCOL_STRUCTURES;
                    if ((err = protocolXML2Put(xdrs, protocol_id, direction, token, logmalloclist, userdefinedtypelist,
                                               data_block, protocolVersion, log_struct_list,
                                               private_flags, malloc_source)) != 0) {
                        // Fetch Structured data
                        break;
                    }

                    putData.data = reinterpret_cast<char*>(data_block);        // Compact memory block with structures
                    auto general_block = (GENERAL_BLOCK*)data_block->opaque_block;
                    putData.opaque_block = general_block->userdefinedtype;
                }

                const unsigned int blocks_before = putDataBlockList->blockCount;
                ambiguous = ambiguous || uda::hasAmbiguousLong(putData);
                addIdamPutDataBlockList(&putData, putDataBlockList);        // Add to the growing list
                if (putDataBlockList->blockCount == blocks_before) {
                    err = ERROR_ALLOCATING_HEAP;
                    break;
                }

            }
            if (err == 0 && ambiguous) {
                err = UDA_AMBIGUOUS_LONG; // after the last block, so that the stream is left in step
            }
            break;
        }

        case XDR_SEND:

            UDA_LOG(UDA_LOG_DEBUG, "send: putDataBlockList Count: %d\n", putDataBlockList->blockCount);

            if (!xdr_u_int(xdrs, &(putDataBlockList->blockCount))) {
                err = UDA_PROTOCOL_ERROR_61;
                break;
            }

            for (unsigned int i = 0; i < putDataBlockList->blockCount; i++) {        // Send multiple put blocks

                PUTDATA_BLOCK& put_block = putDataBlockList->putDataBlock[i];
                uda::NativeLongSendScope long_scope(put_block.data_type, put_block.data, nullptr, put_block.count);

                if (!xdr_putdata_block1(xdrs, &(putDataBlockList->putDataBlock[i]))) {
                    err = UDA_PROTOCOL_ERROR_61;
                    break;
                }

                if (protocolVersionTypeTest(protocolVersion, putDataBlockList->putDataBlock[i].data_type)) {
                    err = UDA_PROTOCOL_ERROR_9999;
                    break;
                }

                if (putDataBlockList->putDataBlock[i].count > 0 ||
                    putDataBlockList->putDataBlock[i].blockNameLength > 0) {    // Data to Send?

                    if (!xdr_putdata_block2(xdrs, &(putDataBlockList->putDataBlock[i]))) {
                        err = UDA_PROTOCOL_ERROR_62;
                        break;
                    }
                }

                if (putDataBlockList->putDataBlock[i].data_type == UDA_TYPE_COMPOUND &&
                    putDataBlockList->putDataBlock[i].opaque_type == UDA_OPAQUE_TYPE_STRUCTURES) {
                    // Structured Data

                    // Create a temporary DATA_BLOCK as the function's argument with structured data

                    //   *** putdata.opaque_count is not used or needed - count is sufficient

                    DATA_BLOCK data_block;
                    initDataBlock(&data_block);
                    data_block.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
                    data_block.data_n = (int)putDataBlockList->putDataBlock[i].count;           // This number (also rank and shape)
                    data_block.opaque_block = putDataBlockList->putDataBlock[i].opaque_block;   // User Defined Type
                    data_block.data = (char*)putDataBlockList->putDataBlock[i].data;            // Compact memory block with structures

                    int protocol_id = UDA_PROTOCOL_STRUCTURES;
                    if ((err = protocolXML2Put(xdrs, protocol_id, direction, token, logmalloclist, userdefinedtypelist,
                                               &data_block, protocolVersion, log_struct_list,
                                               private_flags, malloc_source)) != 0) {
                        // Send Structured data
                        break;
                    }
                }
            }
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_data_block(XDR* xdrs, int direction, const void* str, int protocolVersion)
{
    int err = 0;
    auto data_block = (DATA_BLOCK*)str;

    switch (direction) {
        case XDR_RECEIVE: {
            if (!xdr_data_block1(xdrs, data_block, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_61;
                break;
            }
            if ((err = uda::checkErrorParams(data_block, uda::ErrorParamsFrom::PEER)) != 0) break;

            // Check client/server understands new data types
            // direction == XDR_RECEIVE && protocolVersion == 3 Means Client receiving data from a
            // Version >= 3 Server (Type has to be passed first)

            if (protocolVersionTypeTest(protocolVersion, data_block->data_type) ||
                protocolVersionTypeTest(protocolVersion, data_block->error_type)) {
                err = UDA_PROTOCOL_ERROR_9999;
                break;
            }

            if (data_block->data_n == 0) {
                data_block->data_type = UDA_TYPE_UNKNOWN;
                data_block->rank = 0;
                break;            // No Data to Receive!
            }

            if ((err = allocData(data_block)) != 0) break;        // Allocate Heap Memory

            if (!xdr_data_block2(xdrs, data_block, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_62;
                break;
            }

            if (data_block->error_type != UDA_TYPE_UNKNOWN ||
                data_block->error_param_n > 0) {    // Receive Only if Error Data are available
                if (!xdr_data_block3(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_62;
                    break;
                }

                if (!xdr_data_block4(xdrs, data_block)) {        // Asymmetric Errors
                    err = UDA_PROTOCOL_ERROR_62;
                    break;
                }

            }

            if (data_block->rank > 0) {    // Check if there are Dimensional Data to Receive

                for (unsigned int i = 0; i < data_block->rank; i++) {
                    initDimBlock(&data_block->dims[i]);
                }

                if (!xdr_data_dim1(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_63;
                    break;
                }
                if ((err = uda::checkDimErrorParams(data_block, uda::ErrorParamsFrom::PEER)) != 0) break;

                if (protocolVersion < 3) {
                    for (unsigned int i = 0; i < data_block->rank; i++) {
                        DIMS* dim = &data_block->dims[i];
                        if (protocolVersionTypeTest(protocolVersion, dim->data_type) ||
                            protocolVersionTypeTest(protocolVersion, dim->error_type)) {
                            err = UDA_PROTOCOL_ERROR_9999;
                            break;
                        }
                    }
                    if (err != 0) {
                        break;
                    }
                }

                if ((err = allocDim(data_block)) != 0) break;            // Allocate Heap Memory

                if (!xdr_data_dim2(xdrs, data_block)) {        // Collect Only Uncompressed data
                    err = UDA_PROTOCOL_ERROR_64;
                    break;
                }

                for (unsigned int i = 0; i < data_block->rank; i++) {            // Expand Compressed Regular Vector
                    if ((err = uncompressDim(&(data_block->dims[i]))) != 0) {    // Allocate Heap as required
                        addIdamError(UDA_CODE_ERROR_TYPE, __func__, err,
                                     receivedDimErrorMessage(&data_block->dims[i], err, protocolVersion));
                        break;
                    }
                }
                if (err != 0) {
                    break;
                }

                if (!xdr_data_dim3(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_65;
                    break;
                }

                if (!xdr_data_dim4(xdrs, data_block)) {        // Asymmetric Errors
                    err = UDA_PROTOCOL_ERROR_65;
                    break;
                }

            }

            if (uda::hasAmbiguousLong(*data_block)) {
                err = UDA_AMBIGUOUS_LONG; // the whole block has been read: the stream is in step
            }
            break;
        }

        case XDR_SEND: {

            uda::DataBlockLongSendScope long_scope(*data_block);

            // Check client/server understands new data types

            // direction == XDR_SEND && protocolVersion == 3 Means Server sending data to a Version 3 Client (Type is known)

            UDA_LOG(UDA_LOG_DEBUG, "#1 PROTOCOL: Send/Receive Data Block\n");
            printDataBlock(*data_block);

            if (protocolVersionTypeTest(protocolVersion, data_block->data_type) ||
                protocolVersionTypeTest(protocolVersion, data_block->error_type)) {
                err = UDA_PROTOCOL_ERROR_9999;
                UDA_LOG(UDA_LOG_DEBUG, "PROTOCOL: protocolVersionTypeTest Failed\n");

                break;
            }
            UDA_LOG(UDA_LOG_DEBUG, "#2 PROTOCOL: Send/Receive Data Block\n");
            if (!xdr_data_block1(xdrs, data_block, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_61;
                break;
            }

            if (data_block->data_n == 0) {                // No Data or Dimensions to Send!
                break;
            }

            if (!xdr_data_block2(xdrs, data_block, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_62;
                break;
            }

            if (data_block->error_type != UDA_TYPE_UNKNOWN || data_block->error_param_n > 0) {
                // Only Send if Error Data are available
                if (!xdr_data_block3(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_62;
                    break;
                }
                if (!xdr_data_block4(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_62;
                    break;
                }
            }

            if (data_block->rank > 0) {
                // Dimensional Data to Send

                // Check client/server understands new data types

                if (protocolVersion < 3) {
                    for (unsigned int i = 0; i < data_block->rank; i++) {
                        DIMS* dim = &data_block->dims[i];
                        if (protocolVersionTypeTest(protocolVersion, dim->data_type) ||
                            protocolVersionTypeTest(protocolVersion, dim->error_type)) {
                            err = UDA_PROTOCOL_ERROR_9999;
                            break;
                        }
                    }
                    if (err != 0) {
                        break;
                    }
                }

                // Prepared for this peer and restored when the scope ends: the caller's data block is left as it was
                DimSendScope dim_scope(data_block, protocolVersion);
                if (dim_scope.error() != 0) {
                    err = UDA_PROTOCOL_ERROR_63;
                    break;
                }

                if (!xdr_data_dim1(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_63;
                    break;
                }

                if (!xdr_data_dim2(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_64;
                    break;
                }

                if (!xdr_data_dim3(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_65;
                }

                if (!xdr_data_dim4(xdrs, data_block)) {
                    err = UDA_PROTOCOL_ERROR_65;
                }
            }
            break;
        }

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }

    return err;
}

// Receive a data block list whose length the client already knows (the batch reply layout): unlike the generic
// receive it rejects a count other than the one expected, and releases what it allocated on failure. A block that was
// read but is refused does not fail the list: its errcode is UDA_AMBIGUOUS_LONG and it still has its data, which the
// caller must discard.
int receiveDataBlockList(XDR* xdrs, DATA_BLOCK_LIST* blocks, int protocol_version, int expected_count)
{
    initDataBlockList(blocks);
    DATA_BLOCK_LIST header{};
    if (!xdr_data_block_list(xdrs, &header, protocol_version) || header.count < 0 ||
        (expected_count >= 0 && header.count != expected_count)) {
        return UDA_PROTOCOL_ERROR_1;
    }
    const int count = header.count;
    if (count == 0) {
        return 0;
    }
    blocks->data = static_cast<DATA_BLOCK*>(calloc(count, sizeof(DATA_BLOCK)));
    if (blocks->data == nullptr) {
        return ERROR_ALLOCATING_HEAP;
    }
    for (int i = 0; i < count; ++i) {
        DATA_BLOCK* block = &blocks->data[i];
        initDataBlock(block);
        ++blocks->count;
        const int err = handle_data_block(xdrs, XDR_RECEIVE, block, protocol_version);
        if (err == UDA_AMBIGUOUS_LONG && block->errcode == 0) {
            block->errcode = err;
        } else if (err != 0) {
            freeDataBlockList(blocks);
            return err == UDA_INVALID_ERROR_MODEL ? err : UDA_PROTOCOL_ERROR_2;
        }
    }
    return 0;
}

static int handle_data_block_list(XDR* xdrs, int direction, const void* str, int protocolVersion)
{
    int err = 0;
    auto data_block_list = (DATA_BLOCK_LIST*)str;

    switch (direction) {
        case XDR_RECEIVE: {
            if (!xdr_data_block_list(xdrs, data_block_list, protocolVersion) || data_block_list->count < 0) {
                err = UDA_PROTOCOL_ERROR_1;
                data_block_list->count = 0;
                break;
            }
            const int count = data_block_list->count;
            data_block_list->count = 0;
            data_block_list->data = (DATA_BLOCK*)received_alloc(count, sizeof(DATA_BLOCK), 0);
            if (data_block_list->data == nullptr) {
                err = ERROR_ALLOCATING_HEAP;
                break;
            }
            // The list counts the blocks initialised so far, so that a failure part way leaves it in a state the caller
            // can free
            for (int i = 0; i < count; ++i) {
                DATA_BLOCK* data_block = &data_block_list->data[i];
                initDataBlock(data_block);
                ++data_block_list->count;
                err = handle_data_block(xdrs, XDR_RECEIVE, data_block, protocolVersion);
                if (err != 0) {
                    if (err != UDA_AMBIGUOUS_LONG && err != UDA_INVALID_ERROR_MODEL) {
                        err = UDA_PROTOCOL_ERROR_2;
                    }
                    break;
                }
            }
            break;
        }

        case XDR_SEND: {
            if (!xdr_data_block_list(xdrs, data_block_list, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_2;
                break;
            }
            for (int i = 0; i < data_block_list->count; ++i) {
                DATA_BLOCK* data_block = &data_block_list->data[i];
                int rc = handle_data_block(xdrs, XDR_SEND, data_block, protocolVersion);
                if (rc != 0) {
                    err = UDA_PROTOCOL_ERROR_2;
                    break;
                }
            }
            if (err) break;
            break;
        }

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}

static int handle_request_block(XDR* xdrs, int direction, const void* str, int protocolVersion)
{
    int err = 0;
    auto request_block = (REQUEST_BLOCK*)str;

    switch (direction) {
        case XDR_RECEIVE: {
            if (!xdr_request(xdrs, request_block, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_1;
                break;
            }
            const int num_requests = request_block->num_requests;
            request_block->num_requests = 0;
            request_block->requests = (REQUEST_DATA*)received_alloc(num_requests, sizeof(REQUEST_DATA), 0);
            if (request_block->requests == nullptr) {
                err = ERROR_ALLOCATING_HEAP;
                break;
            }
            // The block counts the requests initialised so far, so that a failure part way leaves it in a state the
            // caller can free
            for (int i = 0; i < num_requests; ++i) {
                initRequestData(&request_block->requests[i]);
                ++request_block->num_requests;
                if (!xdr_request_data(xdrs, &request_block->requests[i], protocolVersion)) {
                    err = UDA_PROTOCOL_ERROR_2;
                    break;
                }
            }
            break;
        }

        case XDR_SEND:
            if (!xdr_request(xdrs, request_block, protocolVersion)) {
                err = UDA_PROTOCOL_ERROR_2;
                break;
            }
            for (int i = 0; i < request_block->num_requests; ++i) {
                if (!xdr_request_data(xdrs, &request_block->requests[i], protocolVersion)) {
                    err = UDA_PROTOCOL_ERROR_2;
                    break;
                }
            }
            if (err) break;
            break;

        case XDR_FREE_HEAP:
            break;

        default:
            err = UDA_PROTOCOL_ERROR_4;
            break;
    }
    return err;
}
