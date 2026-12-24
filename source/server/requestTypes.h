#ifndef UDA_SERVER_REQUESTTYPES_H
#define UDA_SERVER_REQUESTTYPES_H

#include <cstdlib>
#include <memory>
#include <vector>

#include <structures/genStructs.h>
#include <structures/struct.h>

struct FreeTypeList {
    void operator()(USERDEFINEDTYPELIST* types) const
    {
        freeUserDefinedTypeList(types);
        std::free(types);
    }
};

using TypeList = std::unique_ptr<USERDEFINEDTYPELIST, FreeTypeList>;

inline TypeList makeTypeList()
{
    USERDEFINEDTYPELIST* types = nullptr;
    getInitialUserDefinedTypeList(&types);
    return TypeList{types};
}

// The type lists of the requests of one message, one each. A plugin adds its types to the list on every request, and
// they are looked up by name: with one list for all, a request was sent with the layout that an earlier one had given
// the same name, and a list moved by a later request left the pointer of an earlier result dangling. Everything that is
// read for one request, by however many plugins, shares its list. A result points into its list: keep it until the reply
// has been sent.
inline std::vector<TypeList> makeTypeLists(int num_requests)
{
    std::vector<TypeList> lists;
    for (int i = 0; i < num_requests; ++i) {
        lists.push_back(makeTypeList());
    }
    return lists;
}

#endif // UDA_SERVER_REQUESTTYPES_H
