#ifndef UDA_SERVER_STRUCTURETYPEINDEX_H
#define UDA_SERVER_STRUCTURETYPEINDEX_H

#include <cstddef>
#include <functional>
#include <vector>

#include <clientserver/udaStructs.h>
#include <structures/struct.h>

// A structured result holds a pointer to its type definition in the request's type list. A call that reads several
// requests before it replies can have a later request add a type to that list (a plugin does so for each request),
// which may reallocate the list and leave the pointer an earlier request stored dangling. Note where each result's
// definition is as it is read, and point the block at it again once every request has run.
// Not covered: a list reallocated inside one request after it has set the block's pointer (such as the second plugin
// that composite error substitution calls in serverGetData.cpp), since the index is taken when the request returns.

// The position of a structured block's type definition in the type list, or -1 if it has none there.
inline std::ptrdiff_t structureTypeIndex(const DATA_BLOCK* data_block, const USERDEFINEDTYPELIST* types)
{
    if (data_block->opaque_type != UDA_OPAQUE_TYPE_STRUCTURES || data_block->opaque_block == nullptr ||
        types == nullptr || types->userdefinedtype == nullptr) {
        return -1;
    }
    auto* udt = static_cast<const USERDEFINEDTYPE*>(data_block->opaque_block);
    // (std::less orders pointers into different arrays; the built-in operators leave that unspecified)
    const std::less<const USERDEFINEDTYPE*> before;
    const USERDEFINEDTYPE* first = types->userdefinedtype;
    if (before(udt, first) || !before(udt, first + types->listCount)) {
        return -1;
    }
    return udt - types->userdefinedtype;
}

// Point each structured block at its type definition as the list now stands: type_index holds what
// structureTypeIndex gave for each request.
inline void rebindStructureTypes(const std::vector<std::ptrdiff_t>& type_index, DATA_BLOCK_LIST* data_block_list,
                                 const USERDEFINEDTYPELIST* types)
{
    for (std::size_t i = 0; i < type_index.size() && i < static_cast<std::size_t>(data_block_list->count); ++i) {
        if (type_index[i] >= 0 && type_index[i] < types->listCount) {
            data_block_list->data[i].opaque_block = &types->userdefinedtype[type_index[i]];
        }
    }
}

#endif // UDA_SERVER_STRUCTURETYPEINDEX_H
