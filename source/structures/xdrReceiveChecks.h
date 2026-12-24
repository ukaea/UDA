#pragma once

// Checks for counts, ranks and allocations in structured data received from a peer (xdrUserDefinedData.cpp,
// protocolXML2Put.cpp). Header only and internal to those files.
//
// A count or rank read from the wire is a claim by the sender, not something the receiver has seen. These helpers keep
// the arithmetic in size_t, refuse a value no legitimate sender produces, check that an allocation succeeded, and
// leave nothing allocated when a decode is refused (the caller then fails the decode).

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>

#include <clientserver/xdrlib.h>
#include <structures/struct.h>

// The largest rank of an array whose shape is received: netCDF's limit on the dimensions of a variable is 1024 and the
// other formats UDA reads allow fewer
constexpr int RECEIVED_RANK_MAX = 1024;

// The bytes for `count` elements of `elem` bytes and `extra` more, or false when that is not representable
static inline bool received_bytes(long long count, size_t elem, size_t extra, size_t* bytes)
{
    if (count < 0) return false;
    const auto n = static_cast<unsigned long long>(count);
    if (elem != 0 && n > (SIZE_MAX - extra) / elem) return false;
    *bytes = static_cast<size_t>(n) * elem + extra;
    return true;
}

// Allocates `count` elements (zeroed when asked, as an array of pointers is), or returns nullptr (with nothing left allocated) when the size is not representable or the
// allocation fails
static inline char* received_alloc(long long count, size_t elem, size_t extra, bool zeroed = false)
{
    size_t bytes = 0;
    if (!received_bytes(count, elem, extra, &bytes)) return nullptr;
    return static_cast<char*>(zeroed ? calloc(bytes ? bytes : 1, 1) : malloc(bytes ? bytes : 1));
}

// Whether an array of this shape has no more elements than its count says, which is what is received and what those who
// read it by its shape may use. Fewer are allowed
static inline bool received_shape_fits(int rank, const int* shape, long long count)
{
    long long elements = 1;
    bool empty = false;
    for (int i = 0; i < rank; i++) {
        if (shape[i] < 0) return false;
        if (shape[i] == 0) empty = true;
        if (elements <= count) elements *= shape[i];    // both are at most INT_MAX
    }
    return empty || elements <= count;
}

// The rest of the header of a pointer array whose count has been read: the rank, the shape when the rank is above one,
// then storage for the data, which is entered in the malloc log with its shape. Returns the data, or nullptr with
// nothing allocated when the rank is too large, the shape has more elements than the count, the stream ends, or an
// allocation fails.
static inline char* received_pointer_array(XDR* xdrs, LOGMALLOCLIST* logmalloclist, int count, size_t elem, size_t extra,
                                    const char* type, int* rank, int** shape, bool zeroed = false)
{
    *shape = nullptr;
    if (!xdr_int(xdrs, rank)) return nullptr;
    if (*rank > 1) {
        if (*rank > RECEIVED_RANK_MAX) return nullptr;
        auto s = static_cast<int*>(malloc(*rank * sizeof(int)));    // freed via the malloc log registration
        if (s == nullptr) return nullptr;
        if (!xdr_vector(xdrs, reinterpret_cast<char*>(s), *rank, sizeof(int), (xdrproc_t)xdr_int) ||
            !received_shape_fits(*rank, s, count)) {
            free(s);
            return nullptr;
        }
        *shape = s;
    }
    char* d = received_alloc(count, elem, extra, zeroed);
    if (d == nullptr) {
        free(*shape);
        *shape = nullptr;
        return nullptr;
    }
    addMalloc2(logmalloclist, static_cast<void*>(d), count, static_cast<int>(elem), type, *rank, *shape);
    return d;
}

// Whether the definition of a structure held within another was known when its holder was received, so that the layout of
// the holder was checked with it. A list gives the definition of what is held before that of its holder
static inline bool received_before_holder(const USERDEFINEDTYPELIST& types, const USERDEFINEDTYPE* held, const USERDEFINEDTYPE* holder)
{
    const std::less<const USERDEFINEDTYPE*> before;
    const bool in_list = !before(holder, types.userdefinedtype) && before(holder, types.userdefinedtype + types.listCount);
    return !in_list || before(held, holder);
}

// The size of an element of the atomic type that a field's type names, with or without a " *", or 0 when it names another
static inline size_t received_named_size(const char* type)
{
    std::string name = type;
    name.erase(name.find_last_not_of(" *") + 1);
    USERDEFINEDTYPELIST none = {};
    return getsizeof(&none, name.c_str());
}

// Structured data arrives in an SARRAY, whose members the receiver reads directly. Returns why the structure received is
// not one that can be read as an SARRAY of `expected_count` structures, or nullptr when it is. The definition is the
// sender's, adjusted on receipt to this machine. Only what the reads depend on is checked: the size, and that nothing but
// a received pointer is in the place of the two pointers. The storage of a structure starts zeroed.
static inline const char* received_carrier_problem(const USERDEFINEDTYPE& type, const void* data, int expected_count)
{
    constexpr long long pointers_begin = offsetof(SARRAY, shape) < offsetof(SARRAY, data) ? offsetof(SARRAY, shape) : offsetof(SARRAY, data);
    constexpr long long pointers_end = pointers_begin + 2 * sizeof(void*);
    static_assert(offsetof(SARRAY, shape) + offsetof(SARRAY, data) == 2 * pointers_begin + sizeof(void*),
                  "the pointers of an SARRAY are next to each other");

    bool ok = data != nullptr && type.size >= 0 && static_cast<size_t>(type.size) >= sizeof(SARRAY) &&
              (type.fieldcount == 0 || type.compoundfield != nullptr);
    for (int i = 0; ok && i < type.fieldcount; i++) {
        const COMPOUNDFIELD& field = type.compoundfield[i];
        const long long begin = field.offset;
        const long long end =
                begin + (field.pointer ? static_cast<long long>(sizeof(void*)) : static_cast<long long>(field.size) * field.count);
        if (end > pointers_begin && begin < pointers_end) {
            ok = field.pointer && (begin == offsetof(SARRAY, shape) || begin == offsetof(SARRAY, data));
        }
    }
    if (!ok) {
        return "Received Data Structure Incorrect";
    }
    const auto sarray = static_cast<const SARRAY*>(data);
    if (memchr(sarray->type, '\0', MAXELEMENTNAME) == nullptr) {
        return "Received Data Structure Incorrect";
    }
    return sarray->count == expected_count ? nullptr : "Inconsistent S Array Counts";
}
