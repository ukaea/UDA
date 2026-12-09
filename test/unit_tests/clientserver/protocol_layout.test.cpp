// Wire-layout tests for CLIENT_BLOCK and SERVER_BLOCK across protocol versions 10 and 11.
// See docs/protocol/protocol-11.md.
//
// A v11 peer may send fields a v10 peer does not know about. Each block travels as one XDR
// record and the receiver calls xdrrec_skiprecord() before decoding, so the receiver reads only
// the fields it understands (decoding is capped at min(sender version, local version)) and the
// unread tail is discarded with the record. The stream tests below check exactly that.

#include <catch2/catch_test_macros.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/xdrlib.h>

#include <cstring>
#include <vector>

namespace {

constexpr int V10 = 10;
constexpr int V11 = 11;

// In-memory byte pipe behind an xdrrec stream (record-marked, like the TCP connection).
struct Pipe {
    std::vector<char> bytes;
    size_t rd = 0;
};

int pipe_write(void* h, void* buf, int n)
{
    auto* p = static_cast<Pipe*>(h);
    p->bytes.insert(p->bytes.end(), static_cast<char*>(buf), static_cast<char*>(buf) + n);
    return n;
}

int pipe_read(void* h, void* buf, int n)
{
    auto* p = static_cast<Pipe*>(h);
    size_t avail = p->bytes.size() - p->rd;
    size_t k = avail < static_cast<size_t>(n) ? avail : static_cast<size_t>(n);
    if (k == 0) return -1;
    memcpy(buf, p->bytes.data() + p->rd, k);
    p->rd += k;
    return static_cast<int>(k);
}

void make_stream(XDR* x, Pipe* p, enum xdr_op op)
{
#if defined(__APPLE__) || defined(__TIRPC__)
    xdrrec_create(x, 4096, 4096, reinterpret_cast<char*>(p), reinterpret_cast<int (*)(void*, void*, int)>(pipe_read),
                  reinterpret_cast<int (*)(void*, void*, int)>(pipe_write));
#else
    xdrrec_create(x, 4096, 4096, reinterpret_cast<char*>(p), reinterpret_cast<int (*)(char*, char*, int)>(pipe_read),
                  reinterpret_cast<int (*)(char*, char*, int)>(pipe_write));
#endif
    x->x_op = op;
}

CLIENT_BLOCK make_client(int version, unsigned int flags = 0, const char* token = nullptr)
{
    CLIENT_BLOCK c;
    initClientBlock(&c, version, "tester");
    c.pid = 4242;
    c.timeout = 77;
    c.clientFlags = flags;
    c.altRank = 3;
    c.get_nodimdata = 1;
    c.get_meta = 1;
    c.privateFlags = 5;
    strcpy(c.OSName, "linux");
    strcpy(c.DOI, "doi:x");
    c.compressDim = 0; // not on the wire yet: position tests come with the compress-dims rebase. Differs from the initClientBlock default (COMPRESS_DIM)
    if (token != nullptr) {
        c.authenticationBlock.authentication_type = UDA_AUTHENTICATION_BEARER;
        c.authenticationBlock.payload_length = static_cast<unsigned int>(strlen(token));
        c.authenticationBlock.payload = reinterpret_cast<unsigned char*>(strdup(token));
    }
    return c;
}

// Send one record: encode with `send_version` (the sender's negotiated protocol version).
void send_client(Pipe& pipe, CLIENT_BLOCK& c, int send_version)
{
    XDR x;
    make_stream(&x, &pipe, XDR_ENCODE);
    REQUIRE(xdr_client(&x, &c, send_version));
    REQUIRE(xdrrec_endofrecord(&x, 1));
    xdr_destroy(&x);
}

} // namespace

TEST_CASE("client flag bit map is fixed for protocol 11", "[protocol_layout]")
{
    // Overlap is a compile-time check in udaDefines.h; this pins the values on the wire.
    CHECK(CLIENTFLAG_AUTHENTICATE == 1024u);
    CHECK(CLIENTFLAG_BATCH_REPLY == 2048u);
    CHECK(CLIENTFLAG_BATCH_COLLECT == 4096u);
}

TEST_CASE("client block round-trips at v10 and v11", "[protocol_layout]")
{
    for (int v : {V10, V11}) {
        CAPTURE(v);
        Pipe pipe;
        CLIENT_BLOCK in = make_client(v, CLIENTFLAG_CACHE | CLIENTFLAG_BATCH_REPLY);
        send_client(pipe, in, v);

        XDR x;
        make_stream(&x, &pipe, XDR_DECODE);
        CLIENT_BLOCK out;
        initClientBlock(&out, 0, "");
        REQUIRE(xdrrec_skiprecord(&x));
        REQUIRE(xdr_client(&x, &out, v));
        xdr_destroy(&x);

        CHECK(out.version == v);
        CHECK(out.pid == 4242);
        CHECK(out.timeout == 77);
        CHECK(std::string(out.uid) == "tester");
        CHECK(out.clientFlags == (CLIENTFLAG_CACHE | CLIENTFLAG_BATCH_REPLY));
        CHECK(out.altRank == 3);
        CHECK(out.get_nodimdata == 1);
        CHECK(out.get_meta == 1);
        CHECK(out.privateFlags == 5u);
        CHECK(std::string(out.OSName) == "linux");
        CHECK(std::string(out.DOI) == "doi:x");
    }
}

TEST_CASE("v11 client first message decoded by a v10-capped decoder", "[protocol_layout]")
{
    // The client's first message is sent at the client's own version (11), with the
    // authentication flag and a token: the longest possible v11 CLIENT_BLOCK. A v10 server
    // decodes it with its own cap (10). Two records are sent back to back to prove the
    // unread tail of record 1 does not corrupt record 2.
    Pipe pipe;
    CLIENT_BLOCK first = make_client(V11, CLIENTFLAG_AUTHENTICATE, "header.payload.signature");
    CLIENT_BLOCK second = make_client(V10);
    second.pid = 9999;
    send_client(pipe, first, V11);
    send_client(pipe, second, V10);

    XDR x;
    make_stream(&x, &pipe, XDR_DECODE);

    CLIENT_BLOCK out1;
    initClientBlock(&out1, 0, "");
    REQUIRE(xdrrec_skiprecord(&x));
    REQUIRE(xdr_client(&x, &out1, V10));
    CHECK(out1.version == 11);          // the peer's version is reported, so the server can negotiate
    CHECK(out1.pid == 4242);
    CHECK(std::string(out1.uid) == "tester");
    CHECK(out1.clientFlags == CLIENTFLAG_AUTHENTICATE);
    CHECK(out1.privateFlags == 5u);
    CHECK(std::string(out1.DOI) == "doi:x");
    CHECK(out1.authenticationBlock.payload == nullptr);          // not read at v10
    CHECK(out1.compressDim == COMPRESS_DIM);                     // not read at v10: default retained

    CLIENT_BLOCK out2;
    initClientBlock(&out2, 0, "");
    REQUIRE(xdrrec_skiprecord(&x));
    REQUIRE(xdr_client(&x, &out2, V10));
    CHECK(out2.pid == 9999);
    CHECK(out2.version == 10);
    xdr_destroy(&x);

    free(first.authenticationBlock.payload);
}

TEST_CASE("v11 client with a v11 decoder reads the authentication block", "[protocol_layout]")
{
    Pipe pipe;
    CLIENT_BLOCK in = make_client(V11, CLIENTFLAG_AUTHENTICATE, "tok");
    send_client(pipe, in, V11);

    XDR x;
    make_stream(&x, &pipe, XDR_DECODE);
    CLIENT_BLOCK out;
    initClientBlock(&out, 0, "");
    REQUIRE(xdrrec_skiprecord(&x));
    REQUIRE(xdr_client(&x, &out, V11));
    xdr_destroy(&x);

    REQUIRE(out.authenticationBlock.payload != nullptr);
    CHECK(out.authenticationBlock.payload_length == 3);
    CHECK(std::string(reinterpret_cast<char*>(out.authenticationBlock.payload), 3) == "tok");
    free(out.authenticationBlock.payload);
    free(in.authenticationBlock.payload);
}

TEST_CASE("v10 client first message decoded by a v11 server", "[protocol_layout]")
{
    // The block is shorter than a v11 decoder expects. The decoder caps at the sender's version,
    // so it must not try to read the v11 tail, even if a v10 client set bit 1024.
    Pipe pipe;
    CLIENT_BLOCK in = make_client(V10, CLIENTFLAG_AUTHENTICATE);
    send_client(pipe, in, V10);

    XDR x;
    make_stream(&x, &pipe, XDR_DECODE);
    CLIENT_BLOCK out;
    initClientBlock(&out, 0, "");
    REQUIRE(xdrrec_skiprecord(&x));
    REQUIRE(xdr_client(&x, &out, V11));
    xdr_destroy(&x);

    CHECK(out.version == 10);
    CHECK(out.pid == 4242);
    CHECK(std::string(out.DOI) == "doi:x");
    CHECK(out.authenticationBlock.payload == nullptr);
    CHECK(out.compressDim == COMPRESS_DIM);
}

TEST_CASE("server block first exchange: v10 server, client decoding at its own v11", "[protocol_layout]")
{
    // On the first exchange the client does not know the server version and decodes at its own
    // client_version (11), not min(send, recv).
    Pipe pipe;
    SERVER_BLOCK in;
    initServerBlock(&in, V10);
    strcpy(in.msg, "hi");
    strcpy(in.DOI, "doi:s");
    XDR xe;
    make_stream(&xe, &pipe, XDR_ENCODE);
    int unused = 0;
    REQUIRE(xdr_server1(&xe, &in, V10, &unused));
    REQUIRE(xdrrec_endofrecord(&xe, 1));
    xdr_destroy(&xe);

    XDR xd;
    make_stream(&xd, &pipe, XDR_DECODE);
    SERVER_BLOCK out;
    initServerBlock(&out, 0);
    int server_version = 0;
    REQUIRE(xdrrec_skiprecord(&xd));
    REQUIRE(xdr_server1(&xd, &out, V11, &server_version));
    xdr_destroy(&xd);
    CHECK(server_version == V10);
    CHECK(std::string(out.msg) == "hi");
    CHECK(std::string(out.DOI) == "doi:s");
}

TEST_CASE("client block, request block and putdata list share one record", "[protocol_layout]")
{
    for (int negotiated : {V10, V11}) {
        CAPTURE(negotiated);
        Pipe pipe;
        CLIENT_BLOCK c = make_client(V11, CLIENTFLAG_AUTHENTICATE, "tok");
        REQUEST_BLOCK rb = {};
        rb.num_requests = 2;
        PUTDATA_BLOCK_LIST pl = {};
        pl.blockCount = 5;

        XDR xe;
        make_stream(&xe, &pipe, XDR_ENCODE);
        REQUIRE(xdr_client(&xe, &c, negotiated));   // client.version stays 11; capped at negotiated
        REQUIRE(xdr_request(&xe, &rb, negotiated));
        REQUIRE(xdr_putdatablocklist_block(&xe, &pl));
        REQUIRE(xdrrec_endofrecord(&xe, 1));
        xdr_destroy(&xe);

        XDR xd;
        make_stream(&xd, &pipe, XDR_DECODE);
        CLIENT_BLOCK oc;
        initClientBlock(&oc, 0, "");
        REQUEST_BLOCK orb = {};
        PUTDATA_BLOCK_LIST opl = {};
        REQUIRE(xdrrec_skiprecord(&xd));
        REQUIRE(xdr_client(&xd, &oc, negotiated));
        REQUIRE(xdr_request(&xd, &orb, negotiated));
        REQUIRE(xdr_putdatablocklist_block(&xd, &opl));
        xdr_destroy(&xd);

        CHECK(oc.pid == 4242);
        CHECK(orb.num_requests == 2);
        CHECK(opl.blockCount == 5u);
        CHECK((oc.authenticationBlock.payload != nullptr) == (negotiated >= V11));
        free(oc.authenticationBlock.payload);
        free(c.authenticationBlock.payload);
    }
}

TEST_CASE("server block round-trips v10 <-> v11 in both directions", "[protocol_layout]")
{
    // SERVER_BLOCK has no protocol-11 fields: the layout is identical at 10 and 11.
    for (int send_v : {V10, V11}) {
        for (int recv_v : {V10, V11}) {
            CAPTURE(send_v, recv_v);
            Pipe pipe;
            SERVER_BLOCK in;
            initServerBlock(&in, send_v);
            in.error = 7;
            strcpy(in.msg, "hello");
            strcpy(in.OSName, "linux");
            strcpy(in.DOI, "doi:s");

            XDR xe;
            make_stream(&xe, &pipe, XDR_ENCODE);
            int sv_unused = 0;
            REQUIRE(xdr_server1(&xe, &in, send_v, &sv_unused));
            REQUIRE(xdrrec_endofrecord(&xe, 1));
            xdr_destroy(&xe);

            XDR xd;
            make_stream(&xd, &pipe, XDR_DECODE);
            SERVER_BLOCK out;
            initServerBlock(&out, 0);
            int server_version = 0;
            REQUIRE(xdrrec_skiprecord(&xd));
            // The decoding side negotiates min(sender, local)
            REQUIRE(xdr_server1(&xd, &out, recv_v < send_v ? recv_v : send_v, &server_version));
            xdr_destroy(&xd);

            CHECK(out.version == send_v);
            CHECK(server_version == send_v);
            CHECK(out.error == 7);
            CHECK(std::string(out.msg) == "hello");
            CHECK(std::string(out.OSName) == "linux");
            CHECK(std::string(out.DOI) == "doi:s");
        }
    }
}
