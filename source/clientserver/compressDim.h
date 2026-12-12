#ifndef UDA_CLIENTSERVER_COMPRESSDIM_H
#define UDA_CLIENTSERVER_COMPRESSDIM_H

#include "udaStructs.h"
#include "export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*---------------------------------------------------------------
* UDA Lossless Dimensional Data Compressor
*
* Replaces a regular (constant step) dimension array with a starting value and step.
* Compression only happens when the receiving client's
* decoder reproduces every element bit-for-bit.
*
* Returns:  0 if the dimension was compressed
*           1 if it was left uncompressed (irregular, too short, unsupported type or already compressed)
*--------------------------------------------------------------*/
LIBRARY_API int compressDim(DIMS* ddim);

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

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENTSERVER_COMPRESSDIM_H
