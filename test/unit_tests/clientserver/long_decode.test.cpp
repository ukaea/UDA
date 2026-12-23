// A native long is 32 bits on the wire. Where long is wider, the XDR library may write only the low 32 bits of the long it
// decodes into (macOS). Data, error and put arrays decoded into memory that holds something else must not keep any of it.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

#include <cstring>
#include <vector>

namespace {

// Big endian: 5, 2^31 - 1 and 4000000000
const std::vector<unsigned char> WIRE = {0, 0, 0, 5, 0x7f, 0xff, 0xff, 0xff, 0xee, 0x6b, 0x28, 0x00};
constexpr int COUNT = 3;

struct Filled {
    unsigned long values[COUNT];
    Filled() { memset(values, 0x5a, sizeof(values)); }
    char* bytes() { return reinterpret_cast<char*>(values); }
};

template <typename Decode>
void decode(Decode function)
{
    std::vector<char> bytes(WIRE.begin(), WIRE.end());
    XDR x;
    xdrmem_create(&x, bytes.data(), static_cast<u_int>(bytes.size()), XDR_DECODE);
    REQUIRE(function(&x));
    xdr_destroy(&x);
}

// Values from 2^31 are zero extended for the signed type too: a server with a 64-bit long sends the low 32 bits of
// whatever it holds, and a client that relies on receiving 4000000000 must go on doing so.
void check(const Filled& out)
{
    CHECK(out.values[0] == 5UL);
    CHECK(out.values[1] == 2147483647UL);
    CHECK(out.values[2] == 4000000000UL);
}

} // namespace

TEST_CASE("native long arrays decode to the 32 bits on the wire", "[xdr][long]")
{
    const int type = GENERATE(UDA_TYPE_LONG, UDA_TYPE_UNSIGNED_LONG);
    INFO("type " << type);

    Filled out;
    DATA_BLOCK block;
    initDataBlock(&block);
    block.data_n = COUNT;

    SECTION("data") {
        block.data_type = type;
        block.data = out.bytes();
        decode([&](XDR* x) { return xdr_data_block2(x, &block, 11); });
        check(out);
    }
    SECTION("errors") {
        block.error_type = type;
        block.errhi = out.bytes();
        decode([&](XDR* x) { return xdr_data_block3(x, &block); });
        check(out);
    }
    SECTION("lower errors") {
        block.error_type = type;
        block.errasymmetry = 1;
        block.errlo = out.bytes();
        decode([&](XDR* x) { return xdr_data_block4(x, &block); });
        check(out);
    }
    SECTION("put data") {
        PUTDATA_BLOCK put;
        initIdamPutDataBlock(&put);
        put.data_type = type;
        put.count = COUNT;
        put.data = out.bytes();
        decode([&](XDR* x) { return xdr_putdata_block2(x, &put); });
        check(out);
    }
}
