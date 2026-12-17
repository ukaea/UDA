// The error stack in a SERVER_BLOCK is a fixed array of UDA_MAX_ERRORS records, but its length travels on the wire.
// A peer that claims more must make the decode fail, not write past the array (docs/protocol/protocol-11.md).
#include <catch2/catch_test_macros.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaDiagnostics.h>
#include <clientserver/xdrlib.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int V11 = 11;

// Fixed-size memory stream: what a hostile peer's bytes look like once received
struct Wire {
    std::vector<char> buf;
    XDR xdrs;
    explicit Wire(size_t size, enum xdr_op op) : buf(size, 0)
    {
        xdrmem_create(&xdrs, buf.data(), static_cast<u_int>(buf.size()), op);
    }
    ~Wire() { xdr_destroy(&xdrs); }
};

constexpr size_t WIRE_SIZE = 256 * 1024;

// Write a server block the way the server does, but claiming `claimed` error records and sending `records` of them
// (hand-built, so a count the real encoder refuses can be put on the wire).
void write_block(Wire& w, unsigned claimed, unsigned records)
{
    // xdr_server1 refuses to encode a count over the limit, so write the first block's fields directly
    int version = V11;
    int error = 1;
    unsigned n = claimed;
    char msg[STRING_LENGTH] = "hostile";
    char os[STRING_LENGTH] = "";
    char doi[STRING_LENGTH] = "";
    REQUIRE(xdr_int(&w.xdrs, &version));
    REQUIRE(xdr_int(&w.xdrs, &error));
    REQUIRE(xdr_u_int(&w.xdrs, &n));
    REQUIRE(WrapXDRString(&w.xdrs, msg, STRING_LENGTH));
    REQUIRE(WrapXDRString(&w.xdrs, os, STRING_LENGTH));
    REQUIRE(WrapXDRString(&w.xdrs, doi, STRING_LENGTH));
    for (unsigned i = 0; i < records; ++i) {
        int type = 1;
        int code = 1000 + static_cast<int>(i);
        char loc[STRING_LENGTH];
        char text[STRING_LENGTH];
        snprintf(loc, sizeof loc, "location %u", i);
        snprintf(text, sizeof text, "message %u", i);
        REQUIRE(xdr_int(&w.xdrs, &type));
        REQUIRE(xdr_int(&w.xdrs, &code));
        REQUIRE(WrapXDRString(&w.xdrs, loc, STRING_LENGTH));
        REQUIRE(WrapXDRString(&w.xdrs, text, STRING_LENGTH));
    }
}

// Decode the way protocol() does: block #1, then the records if there are any. Returns the overall result.
bool read_block(Wire& w, SERVER_BLOCK* block)
{
    xdr_setpos(&w.xdrs, 0);
    w.xdrs.x_op = XDR_DECODE;
    int server_version = 0;
    if (!xdr_server1(&w.xdrs, block, V11, &server_version)) {
        return false;
    }
    if (block->idamerrorstack.nerrors > 0) {
        initErrorRecords(&block->idamerrorstack);
        return xdr_server2(&w.xdrs, block) != 0;
    }
    return true;
}

} // namespace

TEST_CASE("a server block with the maximum number of error records decodes", "[server_block]")
{
    Wire w(WIRE_SIZE, XDR_ENCODE);
    write_block(w, UDA_MAX_ERRORS, UDA_MAX_ERRORS);

    auto block = std::make_unique<SERVER_BLOCK>();
    initServerBlock(block.get(), V11);
    REQUIRE(read_block(w, block.get()));
    CHECK(block->idamerrorstack.nerrors == UDA_MAX_ERRORS);
    CHECK(block->idamerrorstack.idamerror[0].code == 1000);
    CHECK(block->idamerrorstack.idamerror[UDA_MAX_ERRORS - 1].code == 1000 + UDA_MAX_ERRORS - 1);
    CHECK(strcmp(block->idamerrorstack.idamerror[UDA_MAX_ERRORS - 1].msg,
                 ("message " + std::to_string(UDA_MAX_ERRORS - 1)).c_str()) == 0);
}

TEST_CASE("a server block claiming more error records than the stack holds fails to decode", "[server_block]")
{
    // One over the limit, a little over, and a large count. The records follow, so a decoder that
    // trusted the count would run off the end of the array.
    for (unsigned claimed : {UDA_MAX_ERRORS + 1u, 4u * UDA_MAX_ERRORS, 1000u}) {
        CAPTURE(claimed);
        Wire w(WIRE_SIZE, XDR_ENCODE);
        write_block(w, claimed, claimed);

        auto block = std::make_unique<SERVER_BLOCK>();
        initServerBlock(block.get(), V11);
        CHECK_FALSE(read_block(w, block.get()));
        CHECK(block->idamerrorstack.nerrors == 0); // no partial stack is left for the caller to use
    }
}

TEST_CASE("a server block claiming 2^32-1 error records fails to decode", "[server_block]")
{
    Wire w(WIRE_SIZE, XDR_ENCODE);
    write_block(w, 0xFFFFFFFFu, 2);

    auto block = std::make_unique<SERVER_BLOCK>();
    initServerBlock(block.get(), V11);
    CHECK_FALSE(read_block(w, block.get()));
    CHECK(block->idamerrorstack.nerrors == 0);
}

TEST_CASE("a server block with an error stack over the limit is not encoded", "[server_block]")
{
    // Only reachable through a bug: the stack's own add functions stop at UDA_MAX_ERRORS. The encoder must not read
    // past the array either.
    Wire w(WIRE_SIZE, XDR_ENCODE);
    auto block = std::make_unique<SERVER_BLOCK>();
    initServerBlock(block.get(), V11);
    int server_version = V11;
    block->idamerrorstack.nerrors = UDA_MAX_ERRORS + 1;
    CHECK_FALSE(xdr_server1(&w.xdrs, block.get(), V11, &server_version));
    CHECK_FALSE(xdr_server2(&w.xdrs, block.get()));
}
