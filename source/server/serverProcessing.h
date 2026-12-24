#pragma once

#ifndef UDA_SERVER_SERVERPROCESSING_H
#define UDA_SERVER_SERVERPROCESSING_H

#include <clientserver/udaStructs.h>
#include <clientserver/export.h>
#include <structures/genStructs.h>

int serverProcessing(CLIENT_BLOCK client_block, DATA_BLOCK *data_block);

// serverProcessing reads the dimension models (casting a compressed dimension dereferences its offs and ints arrays), so
// an invalid model supplied by a plugin must be found first. Returns 0, or the error (UNCOMPRESS_INVALID_MODEL ...),
// which is also added to the error stack; the block is then empty (prepareDimsForClient).
int checkDimsBeforeProcessing(DATA_BLOCK* data_block);

// Whether this server may send the block's structures: a server on macOS refuses those with an unsigned long long field
// (structures/untransferredFields.h). To be asked before any of the reply is written. Returns 0, or the error, which is
// also added to the error stack.
int checkStructuresBeforeSending(const DATA_BLOCK* data_block, LOGMALLOCLIST* log_malloc_list,
                                 USERDEFINEDTYPELIST* user_defined_type_list);

#endif // UDA_SERVER_SERVERPROCESSING_H

