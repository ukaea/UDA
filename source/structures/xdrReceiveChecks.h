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

// The rest of the header of a pointer array whose count has been read: the rank, the shape when the rank is above one,
// then storage for the data, which is entered in the malloc log with its shape. Returns the data, or nullptr with
// nothing allocated when the rank is too large, the stream ends, or an allocation fails.
static inline char* received_pointer_array(XDR* xdrs, LOGMALLOCLIST* logmalloclist, int count, size_t elem, size_t extra,
                                    const char* type, int* rank, int** shape, bool zeroed = false)
{
    *shape = nullptr;
    if (!xdr_int(xdrs, rank)) return nullptr;
    if (*rank > 1) {
        if (*rank > RECEIVED_RANK_MAX) return nullptr;
        auto s = static_cast<int*>(malloc(*rank * sizeof(int)));    // freed via the malloc log registration
        if (s == nullptr) return nullptr;
        if (!xdr_vector(xdrs, reinterpret_cast<char*>(s), *rank, sizeof(int), (xdrproc_t)xdr_int)) {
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
