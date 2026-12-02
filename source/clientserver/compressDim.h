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
* Prepare a data block's dimensions for transmission.
*
* If the client set CLIENTFLAG_NO_DIM_COMPRESSION (via data_block->client_block) every dimension is expanded,
* including dimensions a plugin supplied already compressed. Otherwise regular dimensions are compressed in a
* form the receiving protocol version decodes exactly.
*
* Returns:  0 if no problems found
*           Error code from expandDim otherwise
*--------------------------------------------------------------*/
LIBRARY_API int prepareDimsForSend(DATA_BLOCK* data_block, int protocolVersion);

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENTSERVER_COMPRESSDIM_H
