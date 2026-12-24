#ifndef UDA_STRUCTURES_SIZEUSERDEFINEDDATA_H
#define UDA_STRUCTURES_SIZEUSERDEFINEDDATA_H

#include <stdbool.h>
#include <stddef.h>

#include <structures/genStructs.h>
#include <clientserver/export.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Count the bytes of structured (user defined type) data reachable from a data block's root data pointer.
 *
 * Mirrors the traversal performed by xdrUserDefinedData when sending (keep the two in step): the root array and every heap allocation
 * reachable through pointer fields are counted once each, using the counts and sizes registered in the malloc log.
 * Inline (non-pointer) fields are already part of their parent structure's size and are not counted again.
 * Shared or cyclic references (e.g. linked lists) are counted once.
 *
 * @param logmalloclist The malloc log holding the heap allocations of the data.
 * @param userdefinedtypelist The list of known user defined types (used to resolve sub-structure types).
 * @param userdefinedtype The type of the root data (DATA_BLOCK::opaque_block).
 * @param data The root data pointer (DATA_BLOCK::data).
 * @param data_n The number of root structures (DATA_BLOCK::data_n), used only if the root is not in the malloc log.
 * @return The number of bytes of data, or 0 if there is nothing to count.
 */
LIBRARY_API size_t udaSizeOfUserDefinedData(LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist,
                                            USERDEFINEDTYPE* userdefinedtype, void* data, int data_n);

/**
 * Look for a structure that is refused on this platform (untransferredFields.h) among the data that would be sent. The
 * arguments are those of udaSizeOfUserDefinedData. Definitions that the data do not use are not looked at.
 *
 * @param type Set to the definition of the structure that is refused.
 * @param field Set to the field it is refused for.
 * @return Whether there is one. Always false on Linux.
 */
bool udaFindRefusedField(LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist,
                         USERDEFINEDTYPE* userdefinedtype, void* data, int data_n, const USERDEFINEDTYPE** type,
                         const COMPOUNDFIELD** field);

#ifdef __cplusplus
}
#endif

#endif // UDA_STRUCTURES_SIZEUSERDEFINEDDATA_H
