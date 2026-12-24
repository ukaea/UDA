#ifndef UDA_CLIENTSERVER_COMPRESSDIMINTERNAL_H
#define UDA_CLIENTSERVER_COMPRESSDIMINTERNAL_H

// Internal to the protocol layer and the server; not installed. The public dimension compression API
// (compressDim, uncompressDim) is in compressDim.h.

#include "compressDim.h"

#ifdef __cplusplus
#include <functional>
#endif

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
* compressDim targets the current protocol; compressDimForProtocol additionally guarantees the result
* decodes exactly on clients older than protocol 11. Returns as compressDim.
*--------------------------------------------------------------*/
LIBRARY_API int compressDimForProtocol(DIMS* ddim, int protocolVersion);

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
* The message to report when uncompressDim returned err for a dimension received at the given protocol version, which is
* the server's when the server is the older side. Never null; the text is static. Protocol layer only, not exported.
*--------------------------------------------------------------*/
const char* receivedDimErrorMessage(const DIMS* ddim, int err, int protocolVersion);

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
* Server corrections (internal, C++ only): may a compressed integer dimension be corrected by changing its model? True if
* `corrected`, a copy of `original` with other origins and steps, gives bit for bit what `correct` makes of the values
* of `original`. Needs no memory for the dimension's values. False for method 2, which holds the values themselves,
* and for an invalid model.
*
* DimCorrection corrects n values of the dimension's type in place, and returns false if it cannot.
*--------------------------------------------------------------*/
using DimCorrection = std::function<bool(char* values, int n)>;
bool correctedModelIsExact(DIMS* original, DIMS* corrected, const DimCorrection& correct);

/*---------------------------------------------------------------
* Protocol layer: put the dimensions into the form the receiving protocol version must be sent, and restore them
* afterwards, so the data block the caller holds (which may be cached, or sent to another client) is unchanged.
*
*   - regular arrays are compressed, in a form the receiver decodes exactly, unless
*     data_block->client_block.compressDim is zero;
*   - dimensions that are already compressed are expanded if compression is not wanted, or if the receiver is older
*     than protocol 11 and its decoder would not reproduce the values exactly (method 4, 64-bit types, and any
*     model its cumulative or unfused arithmetic evaluates differently);
*   - native long arrays whose values a 32-bit LONG cannot carry to the receiver are sent as the 64-bit type. For a
*     receiver older than protocol 11 that includes negative values, whose sign it does not extend.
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

// While in scope, dimensions sent on this thread are for a cache. Its entries are written at an older protocol version
// but read by this release, so a negative native long keeps its type instead of being widened for an older client.
class CacheDimScope
{
  public:
    CacheDimScope();
    ~CacheDimScope();
    CacheDimScope(const CacheDimScope&) = delete;
    CacheDimScope& operator=(const CacheDimScope&) = delete;

  private:
    bool saved_;
};
#endif

#endif // UDA_CLIENTSERVER_COMPRESSDIMINTERNAL_H
