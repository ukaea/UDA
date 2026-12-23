#ifndef UDA_CLIENT_DETAIL_BATCHREPLY_H
#define UDA_CLIENT_DETAIL_BATCHREPLY_H

// The client's reading of the extended get-batch reply (docs/protocol/protocol-11.md). Private: C++ only, not
// installed (source/client/detail is not part of the header glob), shared by udaClient.cpp and the unit tests that
// read a reply without a server.

#ifdef FATCLIENT
#  error "the extended batch reply is not used by the fat client"
#endif

#include <vector>

#include <client/udaClient.h>

// The request the failure of a batch is attributed to, from the error reply; -1 if it cannot be read, is out of range,
// or (collect) is not -1: the server's error then stands as the error of the whole call, and a warning is logged.
// *desynchronised (optional) is set when the stream is out of step, so that the connection must be closed.
int readBatchFailureIndex(XDR* input, int num_requests, bool collect, bool* desynchronised = nullptr);

// The success reply after the server block: the data block list, the metadata slots if get_meta, and the hierarchical
// data, as one handle per request in `handles` (which must have num_requests elements, all -1). On error no handle
// is left allocated.
// A result that was read but is refused (UDA_AMBIGUOUS_LONG) is a failed request like any other: if collect, its handle
// has the error and no data; if not, the call fails and *failed_index (optional) is set to that request.
int receiveBatchResults(XDR* input, const REQUEST_BLOCK* request_block, bool collect, bool get_meta,
                        CLIENT_FLAGS* client_flags, LOGSTRUCTLIST* log_struct_list, unsigned int private_flags,
                        int malloc_source, int version, std::vector<int>& handles, int* failed_index = nullptr);

#endif // UDA_CLIENT_DETAIL_BATCHREPLY_H
