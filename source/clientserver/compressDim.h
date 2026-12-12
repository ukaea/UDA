#ifndef UDA_CLIENTSERVER_COMPRESSDIM_H
#define UDA_CLIENTSERVER_COMPRESSDIM_H

#include "udaStructs.h"
#include "export.h"

// Clients speaking protocol 11 or later reconstruct compressed dimensions with the per-element
// fused multiply-add model (dim0 + i*diff), and understand 64-bit integer and descending dimensions.
// Clients below protocol 11 reconstruct by cumulative addition in the native type, so the server only
// compresses for them when that legacy decoder also reproduces the data exactly.

// Dimension compression methods (DIMS::method)
//   0  dim[i] = dim0 + i*diff, product rounded before the addition (never contracted to a fused multiply-add)
//   1  multi-domain: domain d holds sams[d] values offs[d] + j*ints[d]                 (fused multiply-add)
//   2  explicit values offs[i]
//   3  single domain: offs[0] + i*ints[0]                                              (fused multiply-add)
//   4  dim[i] = fma(i, diff, dim0); only sent to clients >= protocol 11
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
* decodes exactly on clients older than protocol 11.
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
* Server side, before anything is sent to the client: check every compressed dimension's model (including those a
* plugin supplied) so that a failure is reported to the client as an error instead of a truncated record. A block
* with an invalid model is made empty (data_n = 0), so that it is sent as a block with no data; otherwise the data block
* is not modified.
*
* Returns:  0 if no problems found
*           Error code from validateDim otherwise
*--------------------------------------------------------------*/
LIBRARY_API int prepareDimsForClient(DATA_BLOCK* data_block);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
/*---------------------------------------------------------------
* Protocol layer: put the dimensions into the form the receiving protocol version must be sent, and restore them
* afterwards, so the data block the caller holds (which may be cached, or sent to another client) is unchanged.
*
*   - regular arrays are compressed, in a form the receiver decodes exactly, unless
*     data_block->client_block.compressDim is zero;
*   - dimensions that are already compressed are expanded if compression is not wanted, or if the receiver is older
*     than protocol 11 and its decoder would not reproduce the values exactly (method 4, 64-bit types, and any
*     model its cumulative or unfused arithmetic evaluates differently).
*
* These are internal to the protocol layer (C++ only, not exported: they allocate and may throw).
* beginDimSend sets *err to an error code if a dimension could not be expanded (the dimension is then sent as it
* was). endDimSend must be called with the state beginDimSend returned.
*--------------------------------------------------------------*/
struct DimSendState;
DimSendState* beginDimSend(DATA_BLOCK* data_block, int protocolVersion, int* err);
void endDimSend(DATA_BLOCK* data_block, DimSendState* state);

// Prepares the dimensions on construction and restores them on destruction, however the send ends.
class DimSendScope
{
  public:
    DimSendScope(DATA_BLOCK* data_block, int protocolVersion)
        : data_block_(data_block), state_(beginDimSend(data_block, protocolVersion, &error_))
    {
    }
    ~DimSendScope() { endDimSend(data_block_, state_); }
    DimSendScope(const DimSendScope&) = delete;
    DimSendScope& operator=(const DimSendScope&) = delete;

    int error() const { return error_; }

  private:
    DATA_BLOCK* data_block_;
    int error_ = 0;
    DimSendState* state_;
};
#endif

#endif // UDA_CLIENTSERVER_COMPRESSDIM_H
