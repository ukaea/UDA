// catch includes
#include <catch2/catch_test_macros.hpp>

// std includes
#include <cstring>
#include <vector>

// uda includes
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

namespace {

// Encode a block's type header and payload as the server would, then decode them as a client would.
struct Received {
    int data_type = -1;
    int data_n = -1;
    std::vector<unsigned char> bytes;
};

Received round_trip(DATA_BLOCK& block, int protocol_version)
{
    std::vector<char> wire(4096);

    XDR enc;
    xdrmem_create(&enc, wire.data(), wire.size(), XDR_ENCODE);
    REQUIRE(xdr_data_block1(&enc, &block, protocol_version));
    REQUIRE(xdr_data_block2(&enc, &block, protocol_version));
    xdr_destroy(&enc);

    Received r;
    DATA_BLOCK in = {};
    XDR dec;
    xdrmem_create(&dec, wire.data(), wire.size(), XDR_DECODE);
    REQUIRE(xdr_data_block1(&dec, &in, protocol_version));
    r.data_type = in.data_type;
    r.data_n = in.data_n;
    std::vector<unsigned char> buf(in.data_n);
    in.data = reinterpret_cast<char*>(buf.data());
    REQUIRE(xdr_data_block2(&dec, &in, protocol_version));
    r.bytes = buf;
    xdr_destroy(&dec);
    return r;
}

} // namespace

TEST_CASE( "CAPNP replies are relabelled as unsigned char for pre-v9 peers", "[capnp]" )
{
    std::vector<unsigned char> payload = {0x00, 0x01, 0x7f, 0x80, 0xff, 0xde, 0xad};

    DATA_BLOCK block = {};
    block.data_type = UDA_TYPE_CAPNP;
    block.data_n = static_cast<int>(payload.size());
    block.data = reinterpret_cast<char*>(payload.data());

    DATA_BLOCK_LIST list = {};
    list.count = 1;
    list.data = &block;

    SECTION( "protocol 8: legacy tag, original bytes" )
    {
        legacyCapnpFallback(&list, 8);
        CHECK(block.data_type == UDA_TYPE_UNSIGNED_CHAR);
        auto r = round_trip(block, 8);
        CHECK(r.data_type == UDA_TYPE_UNSIGNED_CHAR);
        CHECK(r.bytes == payload);
        CHECK(block.data == reinterpret_cast<char*>(payload.data())); // payload not copied or freed
    }

    SECTION( "protocol 9 and 11: Cap'n Proto path unchanged" )
    {
        for (int version : {9, 11}) {
            legacyCapnpFallback(&list, version);
            CHECK(block.data_type == UDA_TYPE_CAPNP);
            auto r = round_trip(block, version);
            CHECK(r.data_type == UDA_TYPE_CAPNP);
            CHECK(r.bytes == payload);
        }
    }

    SECTION( "non-CAPNP blocks are untouched" )
    {
        block.data_type = UDA_TYPE_CHAR;
        legacyCapnpFallback(&list, 8);
        CHECK(block.data_type == UDA_TYPE_CHAR);
    }
}
