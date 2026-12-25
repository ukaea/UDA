#ifndef UDA_STRUCTURES_UNTRANSFERREDFIELDS_H
#define UDA_STRUCTURES_UNTRANSFERREDFIELDS_H

// Fields of a structure that xdrUserDefinedData does not send or receive. Internal: not installed.
// pyuda has the same rule in cpyuda/tree_node.pyx.

#include <clientserver/udaTypes.h>

#include <cstring>
#include <initializer_list>
#ifndef _WIN32
#  include <strings.h>
#endif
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

// Whether xdrUserDefinedData has a case for the field's atomic type. A field of any other type is sent only if its type name
// is that of a declared structure
inline bool transferred_atomic_type(const COMPOUNDFIELD& field)
{
    switch (field.atomictype) {
        case UDA_TYPE_CHAR:
        case UDA_TYPE_SHORT:
        case UDA_TYPE_INT:
        case UDA_TYPE_LONG64:
        case UDA_TYPE_UNSIGNED_CHAR:
        case UDA_TYPE_UNSIGNED_SHORT:
        case UDA_TYPE_UNSIGNED_INT:
        case UDA_TYPE_UNSIGNED_LONG64:
        case UDA_TYPE_FLOAT:
        case UDA_TYPE_DOUBLE:
        case UDA_TYPE_STRING:
        case UDA_TYPE_STRING2:
            return true;
        default:
            return false;
    }
}

// Why the field has no data, and what the author of the plugin can do
inline std::string untransferred_reason(const COMPOUNDFIELD& field)
{
    const char* atomic = untransferred_atomic_type(field);
    const std::string type = atomic != nullptr ? atomic : field.type;
    std::string reason = "UDA does not transfer this type in structures: the server plugin should ";
    if (field.atomictype == UDA_TYPE_LONG || field.atomictype == UDA_TYPE_UNSIGNED_LONG) {
        reason += "use long long";
    } else if (atomic != nullptr) {
        reason += "use an array of float or double";
    } else {
        reason += "declare it, or use a type such as long long";
    }
    return "Field " + std::string(field.name) + " has type " + type + ". " + reason;
}

// unsigned long long on macOS
//
// A macOS sender leaves these fields out, and nothing it sends says so. A reader on macOS therefore cannot know where the
// fields that follow are, and a sender cannot know whether its reader does. A structure that has one is refused on macOS by
// both, rather than read with values that may be wrong. On Linux the fields are sent and received.

#ifdef __APPLE__
constexpr bool REFUSES_UNSIGNED_LONG64 = true;
#else
constexpr bool REFUSES_UNSIGNED_LONG64 = false;
#endif

// The names by which gettypeof() knows the type on Linux
inline bool named_unsigned_long64(const char* type)
{
    for (const char* name : {"unsigned long long", "unsigned long long *", "ULONG64", "ULONG64 *", "unsigned long64",
                             "unsigned long64 *"}) {
#ifdef _WIN32
        if (!_stricmp(type, name)) return true;    // MSVC has no strcasecmp
#else
        if (!strcasecmp(type, name)) return true;
#endif
    }
    return false;
}

// The first field for which the structure is refused, or null. (On macOS gettypeof() does not know the type, so a plugin
// that uses it gives the field no atomic type.)
inline const COMPOUNDFIELD* refused_field(const USERDEFINEDTYPE& type)
{
    if (!REFUSES_UNSIGNED_LONG64) return nullptr;
    for (int i = 0; i < type.fieldcount; i++) {
        const COMPOUNDFIELD& field = type.compoundfield[i];
        if (field.atomictype == UDA_TYPE_UNSIGNED_LONG64 ||
            (!transferred_atomic_type(field) && named_unsigned_long64(field.type))) {
            return &field;
        }
    }
    return nullptr;
}

inline std::string refused_reason(const USERDEFINEDTYPE& type, const COMPOUNDFIELD& field)
{
    return "Structure " + std::string(type.name) + " is refused: its field " + field.name +
           " is unsigned long long, which UDA does not transfer in structures to or from macOS. Use long long in the server"
           " plugin, or read it with a client on Linux from a server on Linux";
}

#endif // UDA_STRUCTURES_UNTRANSFERREDFIELDS_H
