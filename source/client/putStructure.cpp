#include "putStructure.h"

#include <clientserver/errorLog.h>
#include <clientserver/stringUtils.h>
#include <clientserver/udaTypes.h>
#include <structures/struct.h>

#include <set>
#include <string>

#include "accAPI.h"

#ifndef FATCLIENT

extern USERDEFINEDTYPELIST* g_user_defined_type_list;

namespace {

// The atomic types that xdrUserDefinedData() encodes
bool has_encoding(int type)
{
    switch (type) {
        case UDA_TYPE_CHAR:
        case UDA_TYPE_SHORT:
        case UDA_TYPE_INT:
        case UDA_TYPE_LONG64:
        case UDA_TYPE_UNSIGNED_CHAR:
        case UDA_TYPE_UNSIGNED_SHORT:
        case UDA_TYPE_UNSIGNED_INT:
#ifndef __APPLE__ // as there
        case UDA_TYPE_UNSIGNED_LONG64:
#endif
        case UDA_TYPE_FLOAT:
        case UDA_TYPE_DOUBLE:
        case UDA_TYPE_STRING:
        case UDA_TYPE_STRING2:
            return true;
        default:
            return false;
    }
}

// The first field, of the structure or of one within it, that would be left out
const COMPOUNDFIELD* field_left_out(const USERDEFINEDTYPE& type, std::set<std::string>& seen)
{
    if (!seen.insert(type.name).second) {
        return nullptr; // a type can point to itself
    }
    for (int i = 0; i < type.fieldcount; ++i) {
        const COMPOUNDFIELD& field = type.compoundfield[i];
        if (has_encoding(field.atomictype)) {
            continue;
        }
        const USERDEFINEDTYPE* inner =
            g_user_defined_type_list != nullptr ? findUserDefinedType(g_user_defined_type_list, field.type, 0) : nullptr;
        if (inner != nullptr) {
            if (const COMPOUNDFIELD* found = field_left_out(*inner, seen)) {
                return found;
            }
        } else if (!field.pointer || !STR_EQUALS(field.type, "void")) { // what a void pointer refers to is checked when it is sent
            return &field;
        }
    }
    return nullptr;
}

} // namespace

int checkPutStructures(const PUTDATA_BLOCK_LIST& blocks)
{
    for (unsigned int i = 0; i < blocks.blockCount; ++i) {
        const PUTDATA_BLOCK& block = blocks.putDataBlock[i];
        if (block.data_type != UDA_TYPE_COMPOUND || block.opaque_type != UDA_OPAQUE_TYPE_STRUCTURES ||
            block.opaque_block == nullptr) {
            continue;
        }
        std::set<std::string> seen;
        const COMPOUNDFIELD* field = field_left_out(*static_cast<const USERDEFINEDTYPE*>(block.opaque_block), seen);
        if (field != nullptr) {
            constexpr int err = 999;
            const std::string message = std::string("The structure cannot be put to the server: a field of type ") + field->type +
                                        " cannot be sent (field " + field->name + ")";
            closeUdaError();
            addIdamError(UDA_CODE_ERROR_TYPE, "checkPutStructures", err, message.c_str());
            UDA_ERROR_STACK* reported = getUdaServerErrorStack(); // where the accessors look
            reported->nerrors = 0;
            concatUdaError(reported);
            closeUdaError();
            return err;
        }
    }
    return 0;
}

#else

int checkPutStructures(const PUTDATA_BLOCK_LIST&)
{
    return 0; // nothing is encoded
}

#endif
