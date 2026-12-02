#ifndef UDA_CLIENTSERVER_COMPRESSDIM_H
#define UDA_CLIENTSERVER_COMPRESSDIM_H

#include "udaStructs.h"
#include "export.h"

// First protocol version whose clients reconstruct compressed dimensions with the per-element
// fused multiply-add model (dim0 + i*diff), and understand 64-bit integer and descending dimensions.
// Clients below this version reconstruct by cumulative addition in the native type, so the server only
// compresses for them when that legacy decoder also reproduces the data exactly.
#define UDA_PROTOCOL_VERSION_LOSSLESS_DIMS 11

// Dimension compression methods (DIMS::method)
//   0  dim[i] = dim0 + i*diff, product rounded before the addition (never contracted to a fused multiply-add)
//   1  multi-domain: domain d holds sams[d] values offs[d] + j*ints[d]                 (fused multiply-add)
//   2  explicit values offs[i]
//   3  single domain: offs[0] + i*ints[0]                                              (fused multiply-add)
//   4  dim[i] = fma(i, diff, dim0); only sent to clients >= UDA_PROTOCOL_VERSION_LOSSLESS_DIMS
// Linear models are evaluated in the dimension's type for floating point data, in double for integer data.
#define UDA_DIM_METHOD_LINEAR       0
#define UDA_DIM_METHOD_LINEAR_FMA   4

#ifdef __cplusplus
extern "C" {
#endif

/*---------------------------------------------------------------
* UDA Lossless Dimensional Data Compressor
*
* Replaces a regular (constant step) dimension array with a starting value and step (method 0 or 4,
* whichever matches how the values were produced). Compression only happens when the receiving client's
* decoder reproduces every element bit-for-bit.
*
* Returns:  0 if the dimension was compressed
*           1 if it was left uncompressed (irregular, too short, unsupported type or already compressed)
*
* compressDim targets the current protocol; compressDimForProtocol additionally guarantees the result
* decodes exactly on clients older than UDA_PROTOCOL_VERSION_LOSSLESS_DIMS.
*--------------------------------------------------------------*/
LIBRARY_API int compressDim(DIMS* ddim);
LIBRARY_API int compressDimForProtocol(DIMS* ddim, int protocolVersion);

/*---------------------------------------------------------------
* UDA Dimensional Data Uncompressor
*
* Returns:  0 if no problems found
*           Error code if a problem occurred (invalid model, unknown method or type, allocation failure)
*
*           DIMS* ->dim           Un-compressed dimensional data
*           DIMS* ->compressed    Unchanged (necessary)
*
* Note: XML based data correction also uses the compression models: New models
* must also have corrections applied.
*--------------------------------------------------------------*/
LIBRARY_API int uncompressDim(DIMS* ddim);

/*---------------------------------------------------------------
* Uncompress a dimension and discard its compression model, leaving a plain dimension array.
*
* Returns:  0 if no problems found (including when the dimension was not compressed)
*           Error code from uncompressDim otherwise (the dimension is then left unchanged)
*--------------------------------------------------------------*/
LIBRARY_API int expandDim(DIMS* ddim);

/*---------------------------------------------------------------
* Check a compressed dimension's model is consistent with its length and type without expanding it.
*
* Returns:  0 if the dimension is not compressed or its model is valid
*           Error code otherwise (UNCOMPRESS_INVALID_MODEL, UNCOMPRESS_UNKNOWN_METHOD, UNKNOWN_DATA_TYPE)
*--------------------------------------------------------------*/
LIBRARY_API int validateDim(DIMS* ddim);

/*---------------------------------------------------------------
* Server side, before anything is sent to the client: apply the client's dimension compression choice
* (data_block->client_block.compressDim). If compression is disabled every compressed dimension, including those
* a plugin supplied compressed, is expanded; otherwise compressed models are validated. Doing this before the
* server block is sent lets any failure be reported to the client as an error instead of a truncated record.
*
* Returns:  0 if no problems found
*           Error code from expandDim or validateDim otherwise
*--------------------------------------------------------------*/
LIBRARY_API int prepareDimsForClient(DATA_BLOCK* data_block);

/*---------------------------------------------------------------
* Protocol layer: compress regular dimensions for transmission, in a form the receiving protocol version decodes
* exactly, unless data_block->client_block.compressDim is zero. Cannot fail: dimensions that cannot be compressed
* are sent as arrays.
*--------------------------------------------------------------*/
LIBRARY_API void compressDimsForSend(DATA_BLOCK* data_block, int protocolVersion);

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENTSERVER_COMPRESSDIM_H
