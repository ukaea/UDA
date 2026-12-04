#include <catch2/catch_test_macros.hpp>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <clientserver/compressDim.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/xdrlib.h>

#include <rpc/rpc.h>

#include <vector>

namespace {

// Encode a client block at one protocol version and decode it at another, as the client and server would.
// Returns the decoded block and the number of encoded bytes the decoder left unread.
struct RoundTrip {
    CLIENT_BLOCK decoded{};
    unsigned int unread_bytes = 0;
};

RoundTrip round_trip(CLIENT_BLOCK sent, int encode_version, int decode_version)
{
    std::vector<char> buffer(64 * 1024);

    XDR encoder;
    xdrmem_create(&encoder, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
    REQUIRE(xdr_client(&encoder, &sent, encode_version));
    const u_int encoded = xdr_getpos(&encoder);
    xdr_destroy(&encoder);

    RoundTrip result;
    initClientBlock(&result.decoded, 0, "");    // as the server does before every receive

    XDR decoder;
    xdrmem_create(&decoder, buffer.data(), encoded, XDR_DECODE);
    REQUIRE(xdr_client(&decoder, &result.decoded, decode_version));
    result.unread_bytes = encoded - xdr_getpos(&decoder);
    xdr_destroy(&decoder);

    return result;
}

CLIENT_BLOCK client_block(int version, int compress_dim)
{
    CLIENT_BLOCK block{};
    initClientBlock(&block, version, "user");
    block.compressDim = compress_dim;
    return block;
}

} // namespace

TEST_CASE("compressDim is serialised from protocol version 11", "[xdr_client]")
{
    const int v11 = UDA_PROTOCOL_VERSION_LOSSLESS_DIMS;

    SECTION("disabled by a version 11 client reaches a version 11 server") {
        auto result = round_trip(client_block(v11, 0), v11, v11);
        REQUIRE(result.decoded.compressDim == 0);
        REQUIRE(result.unread_bytes == 0);
    }
    SECTION("enabled by a version 11 client reaches a version 11 server") {
        auto result = round_trip(client_block(v11, COMPRESS_DIM), v11, v11);
        REQUIRE(result.decoded.compressDim == COMPRESS_DIM);
        REQUIRE(result.unread_bytes == 0);
    }
    SECTION("a version 10 client does not send it: the server keeps its default") {
        auto result = round_trip(client_block(v11 - 1, 0), v11 - 1, v11);
        REQUIRE(result.decoded.compressDim == COMPRESS_DIM);
        REQUIRE(result.unread_bytes == 0);
    }
    SECTION("handshake: a version 11 client to a version 10 server leaves only the trailing field unread") {
        // The handshake client block is a record of its own; the server skips the remainder of the record
        // before the next request, and later requests are encoded at the negotiated version.
        auto result = round_trip(client_block(v11, 0), v11, v11 - 1);
        REQUIRE(result.decoded.compressDim == COMPRESS_DIM);
        REQUIRE(result.unread_bytes == 4);
    }
    SECTION("after negotiation both sides use version 10 and agree") {
        auto result = round_trip(client_block(v11, 0), v11 - 1, v11 - 1);
        REQUIRE(result.decoded.compressDim == COMPRESS_DIM);
        REQUIRE(result.unread_bytes == 0);
    }
}

TEST_CASE("noDimCompression property controls the client block compressDim field", "[compress_dim][client]")
{
    auto compress_dim_sent = [] {
        CLIENT_BLOCK block;
        initClientBlock(&block, 0, "");
        updateClientBlock(&block, udaClientFlags(), 0);
        return block.compressDim;
    };

    udaResetProperties();
    REQUIRE(udaGetProperty("noDimCompression") == 0);
    REQUIRE(compress_dim_sent() == COMPRESS_DIM);

    udaSetProperty("noDimCompression");
    REQUIRE(udaGetProperty("noDimCompression") == 1);
    REQUIRE(compress_dim_sent() == 0);

    SECTION("udaResetProperty restores compression") {
        udaResetProperty("noDimCompression");
        REQUIRE(compress_dim_sent() == COMPRESS_DIM);
    }
    SECTION("udaResetProperties restores compression") {
        udaResetProperties();
        REQUIRE(udaGetProperty("noDimCompression") == 0);
        REQUIRE(compress_dim_sent() == COMPRESS_DIM);
    }
}
