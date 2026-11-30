#include "sizeUserDefinedData.h"

#include <cstring>
#include <limits>
#include <unordered_set>

#include <clientserver/stringUtils.h>
#include <clientserver/udaTypes.h>
#include <logging/logging.h>

#include "struct.h"

namespace {

struct SizeContext {
    LOGMALLOCLIST* logmalloclist;
    USERDEFINEDTYPELIST* userdefinedtypelist;
    std::unordered_set<const void*> visited;
    int depth = 0;
    size_t total = 0;
};

void add_bytes(SizeContext& ctx, size_t count, size_t size)
{
    constexpr size_t max = std::numeric_limits<size_t>::max();
    if (size != 0 && count > (max - ctx.total) / size) {
        ctx.total = max;
    } else {
        ctx.total += count * size;
    }
}

// Look up the allocation that the pointer stored at `field` points to.
// Returns false if the pointer is null or the allocation has already been counted.
bool lookup_allocation(SizeContext& ctx, void* field, int* count, int* size, const char** type, int* rank = nullptr)
{
    *count = 0;
    *size = 0;
    *type = nullptr;
    if (rank != nullptr) {
        *rank = 0;
    }

    void* target = *(void**)field;
    if (target == nullptr || !ctx.visited.insert(target).second) {
        return false;
    }

    int r;
    int* shape;
    findMalloc2(ctx.logmalloclist, field, count, size, type, &r, &shape);
    if (rank != nullptr) {
        *rank = r;
    }
    return true;
}

void add_allocation(SizeContext& ctx, void* field)
{
    int count;
    int size;
    const char* type;
    if (lookup_allocation(ctx, field, &count, &size, &type) && count > 0 && size > 0) {
        add_bytes(ctx, (size_t)count, (size_t)size);
    }
}

void size_structure(SizeContext& ctx, USERDEFINEDTYPE* udt, char* base);

// Count a heap array of structures (or voided atomic data) pointed to by the pointer stored at `field`.
void size_pointer_to_type(SizeContext& ctx, void* field, const char* field_type)
{
    int count;
    int size;
    const char* type;
    if (!lookup_allocation(ctx, field, &count, &size, &type) || count <= 0 || size <= 0) {
        return;
    }

    add_bytes(ctx, (size_t)count, (size_t)size);

    // As in xdrUserDefinedData: the logged type identifies the structure, unless it is 'unknown' (SOAP/DOM redirection)
    if (type == nullptr || STR_EQUALS(type, "unknown")) {
        type = field_type;
    }

    USERDEFINEDTYPE* utype = findUserDefinedType(ctx.userdefinedtypelist, type, 0);
    if (utype == nullptr || utype->size <= 0) {
        return;     // voided atomic data: no further pointers to follow
    }

    // Recurse into each element. The element count is derived from the total bytes, as the logged count and size
    // may describe the same heap differently (e.g. 'unknown' allocations)
    size_t elements = ((size_t)count * (size_t)size) / (size_t)utype->size;
    char* heap = *(char**)field;
    for (size_t i = 0; i < elements; ++i) {
        size_structure(ctx, utype, heap + i * utype->size);
    }
}

// Count a pointer to a string or to an array of strings (see the UDA_TYPE_STRING case in xdrUserDefinedData)
void size_string_pointer(SizeContext& ctx, const COMPOUNDFIELD& field, void* p)
{
    int count;
    int size;
    int rank;
    const char* type;

    if (!lookup_allocation(ctx, p, &count, &size, &type, &rank)) {
        return;
    }

    char** strings = *(char***)p;
    int nstr = count;

    if (STR_EQUALS(field.type, "STRING *")) {
        // char** : the pointer array, then each individual string
        if (count <= 0 || size <= 0) {
            return;
        }
        add_bytes(ctx, (size_t)count, (size_t)size);
    } else if (rank == 0) {
        // A single string of arbitrary length
        if (count > 0 && size > 0) {
            add_bytes(ctx, (size_t)count, (size_t)size);
        }
        return;
    } else if (nstr == 0 && field.rank == 1 && field.shape != nullptr && field.shape[0] > 0) {
        nstr = field.shape[0];      // fixed length array of strings, not in the log
    } else {
        add_bytes(ctx, (size_t)count, (size_t)size);
    }

    for (int i = 0; i < nstr; ++i) {
        if (strings[i] == nullptr) {
            continue;
        }
        int c;
        int s;
        const char* t;
        if (lookup_allocation(ctx, &strings[i], &c, &s, &t)) {
            if (c > 0 && s > 0) {
                add_bytes(ctx, (size_t)c, (size_t)s);
            } else {
                add_bytes(ctx, strlen(strings[i]) + 1, 1);     // sent by strlen when not logged
            }
        }
    }
}

// Count all heap data reachable through the pointer fields of a single structure located at `base`.
// The structure's own bytes are counted by the caller.
void size_structure(SizeContext& ctx, USERDEFINEDTYPE* udt, char* base)
{
    if (ctx.depth >= MAXRECURSIVEDEPTH) {
        UDA_LOG(UDA_LOG_DEBUG, "Maximum recursive depth reached sizing type %s\n", udt->name);
        return;
    }
    ++ctx.depth;

    for (int j = 0; j < udt->fieldcount; ++j) {
        const COMPOUNDFIELD& field = udt->compoundfield[j];
        void* p = base + field.offset;

        switch (field.atomictype) {
            // Atomic types handled explicitly by xdrUserDefinedData: pointer data is a single logged allocation,
            // otherwise the data is inline
            case UDA_TYPE_FLOAT:
            case UDA_TYPE_DOUBLE:
            case UDA_TYPE_SHORT:
            case UDA_TYPE_UNSIGNED_CHAR:
            case UDA_TYPE_UNSIGNED_SHORT:
            case UDA_TYPE_INT:
            case UDA_TYPE_UNSIGNED_INT:
            case UDA_TYPE_LONG64:
            case UDA_TYPE_UNSIGNED_LONG64:
            case UDA_TYPE_CHAR:
            case UDA_TYPE_STRING2:
                if (field.pointer) {
                    add_allocation(ctx, p);
                }
                break;

            case UDA_TYPE_STRING:
                if (field.pointer || field.rank == 0) {
                    size_string_pointer(ctx, field, p);
                } else if (field.rank == 1 && STR_EQUALS(field.type, "STRING *")) {
                    // Fixed length array of pointers to strings
                    auto strings = (char**)p;
                    for (int i = 0; i < field.count; ++i) {
                        add_allocation(ctx, &strings[i]);
                    }
                }
                // else: fixed length strings held inline
                break;

            default:
                // User defined types, void pointers and other atomic types
                if (field.pointer) {
                    size_pointer_to_type(ctx, p, field.type);
                } else {
                    // Inline sub-structures: bytes already counted, but follow their pointers
                    USERDEFINEDTYPE* utype = findUserDefinedType(ctx.userdefinedtypelist, field.type, 0);
                    if (utype != nullptr && utype->size > 0) {
                        for (int i = 0; i < field.count; ++i) {
                            size_structure(ctx, utype, (char*)p + i * utype->size);
                        }
                    }
                }
                break;
        }
    }

    --ctx.depth;
}

} // namespace

size_t udaSizeOfUserDefinedData(LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist,
                                USERDEFINEDTYPE* userdefinedtype, void* data, int data_n)
{
    if (logmalloclist == nullptr || userdefinedtypelist == nullptr || userdefinedtype == nullptr || data == nullptr) {
        return 0;
    }

    SizeContext ctx{logmalloclist, userdefinedtypelist, {}};

    // The root is sent as the data pointer field of an SARRAY carrier, so it is sized like any other pointer field
    int count;
    int size;
    const char* type;
    findMalloc(logmalloclist, (void*)&data, &count, &size, &type);

    if (count > 0 && size > 0) {
        size_pointer_to_type(ctx, (void*)&data, userdefinedtype->name);
    } else if (data_n > 0) {
        // Not in the malloc log: fall back to the data block's own description of the root array
        ctx.visited.insert(data);
        add_bytes(ctx, (size_t)data_n, (size_t)userdefinedtype->size);
        for (int i = 0; i < data_n; ++i) {
            size_structure(ctx, userdefinedtype, (char*)data + i * userdefinedtype->size);
        }
    }

    return ctx.total;
}
