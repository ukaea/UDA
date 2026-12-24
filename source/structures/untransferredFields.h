#ifndef UDA_STRUCTURES_UNTRANSFERREDFIELDS_H
#define UDA_STRUCTURES_UNTRANSFERREDFIELDS_H

// Fields of a structure that xdrUserDefinedData does not send or receive. Internal: not installed.
// pyuda has the same rule in cpyuda/tree_node.pyx.

#include <clientserver/udaTypes.h>

#include <cstring>
#include <string>

#include "genStructs.h"

// The name of the field's type if it is an atomic type that is not transferred, otherwise null. The atomic type decides
// and not the type name: a LONG64 field that is named long is transferred, and udaNameType() names a LONG field int.
inline const char* untransferred_atomic_type(const COMPOUNDFIELD& field)
{
    if (!strcmp(field.type, "void")) return nullptr;    // sent as the type its data were logged with
    switch (field.atomictype) {
        case UDA_TYPE_LONG:          return "long";
        case UDA_TYPE_UNSIGNED_LONG: return "unsigned long";
        case UDA_TYPE_COMPLEX:       return "COMPLEX";
        case UDA_TYPE_DCOMPLEX:      return "DCOMPLEX";
        default:                     return nullptr;
    }
}

// Why the field has no data, and what the author of the plugin can do
inline std::string untransferred_reason(const COMPOUNDFIELD& field)
{
    const char* atomic = untransferred_atomic_type(field);
    const std::string type = atomic != nullptr ? atomic : field.type;
    std::string reason = "UDA does not transfer this type in structures: the server plugin should ";
    if (field.atomictype == UDA_TYPE_LONG) {
        reason += "use long long";
    } else if (field.atomictype == UDA_TYPE_UNSIGNED_LONG) {
        reason += "use unsigned long long";
    } else if (atomic != nullptr) {
        reason += "use an array of float or double";
    } else {
        reason += "declare it, or use a type such as long long";
    }
    return "Field " + std::string(field.name) + " has type " + type + ". " + reason;
}

#endif // UDA_STRUCTURES_UNTRANSFERREDFIELDS_H
