#ifndef UDA_CLIENTSERVER_ERRORPARAMS_H
#define UDA_CLIENTSERVER_ERRORPARAMS_H

// The numbers of error model parameters in a data block and in its dimensions. Internal: not installed.

#include "udaStructs.h"

namespace uda {

// Check the number of a data block's own parameters, or those of its dimensions, before anything uses them as a length.
// The client checks what it receives, the server what a plugin returned.
//   - a negative number means none, as it always has (a plugin may have left the field unset): it is set to 0;
//   - so is one that is too large in a block without data, as no parameters are sent with it;
//   - so is one that is too large where there is no error model, if a plugin returned it: the number means nothing then,
//     and a plugin that allocates its own dimensions may have left it unset. In a received block the parameters follow in
//     the stream, so there it is an error;
//   - any other that is too large is an error. It is set to 0 as well, so that the block is safe to print and free.
// Returns 0 or UDA_INVALID_ERROR_MODEL. Adds nothing to the error stack: a cache entry that is refused is only a miss.
enum class ErrorParamsFrom { PEER, PLUGIN };
int checkErrorParams(DATA_BLOCK* data_block, ErrorParamsFrom from);
int checkDimErrorParams(DATA_BLOCK* data_block, ErrorParamsFrom from);

} // namespace uda

#endif // UDA_CLIENTSERVER_ERRORPARAMS_H
