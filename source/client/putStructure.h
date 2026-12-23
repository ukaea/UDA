#ifndef UDA_CLIENT_PUTSTRUCTURE_H
#define UDA_CLIENT_PUTSTRUCTURE_H

#include <clientserver/udaStructs.h>

// Internal to the client library: not installed.

// Structured data are sent field by field, and a field of a type without an encoding is left out with no error. Refuses a
// put of a structure that has one: returns an error code, with the error recorded for the accessors, or 0.
int checkPutStructures(const PUTDATA_BLOCK_LIST& blocks);

#endif // UDA_CLIENT_PUTSTRUCTURE_H
