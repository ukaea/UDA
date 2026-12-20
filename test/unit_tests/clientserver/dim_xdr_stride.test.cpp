// The element size handed to xdr_vector must be the width of the element its routine encodes. A mismatch is invisible
// where the native type happens to have that width (an 8 byte long) and corrupts every array on a platform where it
// does not (a 4 byte long): the stride is then shorter than the 64-bit element, writes overlap and values are lost.
//
// This is the only guard for the element size on platforms where long is 8 bytes. The Windows job does not build these
// tests, so on Windows itself nothing checks it: the stride here is what the codec is given, not what a 4 byte long
// would do. It is a separate executable because it replaces xdr_vector for the whole program: every XDR call in it
// goes through the copy below, not the library's.

#include <catch2/catch_test_macros.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

#include <vector>

#ifndef _WIN32
// Record what each xdr_vector call is given. The test executable's definition is the one the codec (linked in
// statically) calls: it does what the library's does, one element at a time, and notes the pair.
namespace {
struct VectorCall {
    xdrproc_t proc;
    u_int elemsize;
};
std::vector<VectorCall>* g_vector_calls = nullptr;
} // namespace

extern "C" bool_t xdr_vector(XDR* xdrs, char* basep, u_int nelem, u_int elemsize, xdrproc_t xdr_elem)
{
    if (g_vector_calls != nullptr) {
        g_vector_calls->push_back({xdr_elem, elemsize});
    }
    for (u_int i = 0; i < nelem; ++i, basep += elemsize) {
        if (!(*xdr_elem)(xdrs, basep, ~0u)) {
            return 0;
        }
    }
    return 1;
}

namespace {

size_t width_of(xdrproc_t proc)
{
    auto is = [&](auto fn) { return reinterpret_cast<void*>(proc) == reinterpret_cast<void*>(fn); };
    if (is(xdr_char) || is(xdr_u_char)) return sizeof(char);
    if (is(xdr_short) || is(xdr_u_short)) return sizeof(short);
    if (is(xdr_int) || is(xdr_u_int)) return sizeof(int);
    if (is(xdr_long)) return sizeof(long);
    if (is(xdr_u_long)) return sizeof(unsigned long);
    if (is(xdr_int64_t) || is(xdr_uint64_t)) return sizeof(int64_t);
    if (is(xdr_float)) return sizeof(float);
    if (is(xdr_double)) return sizeof(double);
    return 0;
}

} // namespace

TEST_CASE("every array the dimension codec writes steps by the width of its element", "[dim_xdr_stride]")
{
    const int types[] = {UDA_TYPE_CHAR,          UDA_TYPE_SHORT,          UDA_TYPE_INT,          UDA_TYPE_LONG,
                         UDA_TYPE_LONG64,        UDA_TYPE_FLOAT,          UDA_TYPE_DOUBLE,       UDA_TYPE_UNSIGNED_CHAR,
                         UDA_TYPE_UNSIGNED_SHORT, UDA_TYPE_UNSIGNED_INT,  UDA_TYPE_UNSIGNED_LONG, UDA_TYPE_UNSIGNED_LONG64,
                         UDA_TYPE_COMPLEX,       UDA_TYPE_DCOMPLEX};
    std::vector<char> arrays[7];
    for (auto& a : arrays) a.assign(16 * 16, 0);
    std::vector<int> sams(16, 1);
    std::vector<char> buffer(1 << 16);

    size_t checked = 0;
    for (int type : types) {
        for (int method = -1; method <= 3; ++method) {            // -1: not compressed
            DATA_BLOCK block;
            initDataBlock(&block);
            block.rank = 1;
            DIMS dims;
            initDimBlock(&dims);
            block.dims = &dims;
            dims.data_type = type;
            dims.error_type = type;
            dims.errasymmetry = 1;
            dims.dim_n = 3;
            dims.compressed = method >= 0 ? 1 : 0;
            dims.method = method >= 0 ? method : 0;
            dims.udoms = 3;
            dims.sams = sams.data();
            dims.offs = arrays[0].data();
            dims.ints = arrays[1].data();
            dims.dim = arrays[2].data();
            dims.errhi = arrays[3].data();
            dims.errlo = arrays[4].data();

            std::vector<VectorCall> calls;
            g_vector_calls = &calls;
            XDR x;
            xdrmem_create(&x, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
            (void)xdr_data_dim2(&x, &block);
            (void)xdr_data_dim3(&x, &block);
            (void)xdr_data_dim4(&x, &block);
            xdr_destroy(&x);
            g_vector_calls = nullptr;

            for (const VectorCall& c : calls) {
                const size_t width = width_of(c.proc);
                INFO("type " << type << " method " << method);
                if (width != 0) {                 // a routine this test knows: complex types pass twice the count
                    CHECK(c.elemsize == width);
                    ++checked;
                }
            }
        }
    }
    CHECK(checked > 100);
}
#endif
