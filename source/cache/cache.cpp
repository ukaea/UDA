#include "cache.h"

#include <clientserver/xdrlib.h>
#include <clientserver/protocol.h>
#include <clientserver/initStructs.h>
#include <clientserver/compressDimInternal.h>

#include <memory>

void writeCacheData(FILE* fp, LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist,
                    const DATA_BLOCK* data_block, int protocolVersion, LOGSTRUCTLIST* log_struct_list,
                    unsigned int private_flags, int malloc_source)
{
    XDR xdrs;
    xdrstdio_create(&xdrs, fp, XDR_ENCODE);

    // A cache stores dimensions expanded, never as compression models. Sending prepares the dimensions for the peer,
    // compressing them for its protocol version, and a cache has no one peer: it is read at whatever version the next
    // reader runs, which may be an older release whose decoder does not know a model (method 4 reads uninitialised
    // memory in 2.9.3) or evaluates it differently (cumulative addition against origin + i*step). Asking for no
    // compression on a copy of the block also expands a model a plugin supplied. The copy shares the arrays; the
    // dimensions are restored when the send ends.
    auto uncompressed = std::make_unique<DATA_BLOCK>(*data_block);
    uncompressed->client_block.compressDim = 0;

    int token;
    DATA_BLOCK_LIST data_block_list;
    data_block_list.count = 1;
    data_block_list.data = uncompressed.get();
    protocol2(&xdrs, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, &token, logmalloclist, userdefinedtypelist,
              &data_block_list, protocolVersion, log_struct_list, private_flags, malloc_source);

    xdr_destroy(&xdrs);     // Destroy before the  file otherwise a segmentation error occurs
}

DATA_BLOCK*
readCacheData(FILE* fp, LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist, int protocolVersion,
              LOGSTRUCTLIST* log_struct_list, unsigned int private_flags, int malloc_source)
{
    XDR xdrs;
    xdrstdio_create(&xdrs, fp, XDR_DECODE);

    DATA_BLOCK_LIST data_block_list;
    initDataBlockList(&data_block_list);

    int token;
    protocol2(&xdrs, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_RECEIVE, &token, logmalloclist, userdefinedtypelist,
              &data_block_list, protocolVersion, log_struct_list, private_flags, malloc_source);

    xdr_destroy(&xdrs);     // Destroy before the  file otherwise a segmentation error occurs

    return data_block_list.data;
}