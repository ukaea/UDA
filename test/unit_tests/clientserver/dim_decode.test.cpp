// A long is 32 bits on the wire. Decoding it into a 64-bit long, the XDR library may zero extend it (libtirpc) or write
// only its low 32 bits and leave the rest of the long as it was (macOS): the dimension codec keeps the 32 bits that
// were on the wire, at every site that decodes a native long. These decode known wire bytes (big endian)
// into memory filled with ones, so a library that leaves the upper half alone shows.

#include <catch2/catch_test_macros.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

#include <cstdint>
#include <vector>

namespace {

// The value that a signed long dimension decodes to for the wire word fffffffb: the 32-bit XDR integer -5
constexpr long SIGNED_FFFFFFFB = -5;
constexpr unsigned long UNSIGNED_FFFFFFFB = 4294967291UL;

struct OneDim {
    DATA_BLOCK block;
    DIMS dims;
    OneDim(int type, int n)
    {
        initDataBlock(&block);
        block.rank = 1;
        initDimBlock(&dims);
        block.dims = &dims;
        dims.data_type = type;
        dims.dim_n = n;
    }
};

template <typename F>
void decode(DATA_BLOCK& block, F fn, const std::vector<unsigned char>& wire)
{
    std::vector<char> bytes(wire.begin(), wire.end());
    XDR x;
    xdrmem_create(&x, bytes.data(), static_cast<u_int>(bytes.size()), XDR_DECODE);
    REQUIRE(fn(&x, &block));
    xdr_destroy(&x);
}

template <typename T>
struct Filled {
    T v[2] = {static_cast<T>(~0UL), static_cast<T>(~0UL)};
    char* bytes() { return reinterpret_cast<char*>(v); }
};

const std::vector<unsigned char> FFFFFFFB_THEN_7 = {0xff, 0xff, 0xff, 0xfb, 0x00, 0x00, 0x00, 0x07};

// the model arrays, methods 1 to 3: sams (method 1), then offs, then ints
std::vector<unsigned char> model_wire(int method)
{
    std::vector<unsigned char> wire;
    if (method == 1) {
        wire = {0, 0, 0, 1, 0, 0, 0, 1};
    }
    wire.insert(wire.end(), FFFFFFFB_THEN_7.begin(), FFFFFFFB_THEN_7.end());          // offs
    if (method == 1) {
        wire.insert(wire.end(), FFFFFFFB_THEN_7.begin(), FFFFFFFB_THEN_7.end());      // ints
    } else if (method == 3) {
        wire = FFFFFFFB_THEN_7;                                                      // one offset, one interval
    }
    return wire;
}

template <typename T>
void check_sites(int type, T expected_big)
{
    SECTION("values") {
        Filled<T> out;
        OneDim d(type, 2);
        d.dims.dim = out.bytes();
        decode(d.block, xdr_data_dim2, FFFFFFFB_THEN_7);
        CHECK(out.v[0] == expected_big);
        CHECK(out.v[1] == 7);
    }
    SECTION("error arrays") {
        Filled<T> hi, lo;
        OneDim d(UDA_TYPE_INT, 2);
        d.dims.error_type = type;
        d.dims.errasymmetry = 1;
        d.dims.errhi = hi.bytes();
        d.dims.errlo = lo.bytes();
        decode(d.block, xdr_data_dim3, FFFFFFFB_THEN_7);
        decode(d.block, xdr_data_dim4, FFFFFFFB_THEN_7);
        CHECK(hi.v[0] == expected_big);
        CHECK(hi.v[1] == 7);
        CHECK(lo.v[0] == expected_big);
        CHECK(lo.v[1] == 7);
    }
    SECTION("model arrays, methods 1 to 3") {
        for (int method = 1; method <= 3; ++method) {
            INFO("method " << method);
            Filled<T> offs, ints;
            int sams[2] = {1, 1};
            OneDim d(type, 2);
            d.dims.compressed = 1;
            d.dims.method = method;
            d.dims.udoms = method == 3 ? 1 : 2;
            d.dims.sams = sams;
            d.dims.offs = offs.bytes();
            d.dims.ints = ints.bytes();
            decode(d.block, xdr_data_dim2, model_wire(method));
            CHECK(offs.v[0] == expected_big);
            if (method == 1 || method == 2) CHECK(offs.v[1] == 7);
            if (method == 1) CHECK(ints.v[0] == expected_big);
            if (method == 1) CHECK(ints.v[1] == 7);
            if (method == 3) CHECK(ints.v[0] == 7);       // the second word of the wire
        }
    }
}

} // namespace

TEST_CASE("signed native long dimension values keep the 32 bits that were on the wire", "[dim_decode]")
{
    if (sizeof(long) == 4) SKIP("long is 32 bits here: nothing is left to normalise");
    check_sites<long>(UDA_TYPE_LONG, SIGNED_FFFFFFFB);
}

TEST_CASE("unsigned native long dimension values keep the 32 bits that were on the wire", "[dim_decode]")
{
    if (sizeof(long) == 4) SKIP("long is 32 bits here: nothing is left to normalise");
    check_sites<unsigned long>(UDA_TYPE_UNSIGNED_LONG, UNSIGNED_FFFFFFFB);
}
