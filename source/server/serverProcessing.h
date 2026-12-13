#pragma once

#ifndef UDA_SERVER_SERVERPROCESSING_H
#define UDA_SERVER_SERVERPROCESSING_H

#include <clientserver/udaStructs.h>
#include <clientserver/export.h>

int serverProcessing(CLIENT_BLOCK client_block, DATA_BLOCK *data_block);

// serverProcessing reads the dimension models (casting a compressed dimension dereferences its offs and ints arrays), so
// an invalid model supplied by a plugin must be found first. Returns 0, or the error (UNCOMPRESS_INVALID_MODEL ...),
// which is also added to the error stack; the block is then empty (prepareDimsForClient).
int checkDimsBeforeProcessing(DATA_BLOCK* data_block);

#endif // UDA_SERVER_SERVERPROCESSING_H

