// Dimensions of the native long types travel as 32 bits (xdr_long, xdr_u_long). Where long is 64 bits an array with a
// value outside that range is sent as the 64-bit type, so every coordinate arrives as it was sent, whatever the
// protocol version and whether the dimension is compressed. Values that fit keep their type, except that a peer older
// than 2.10 gets a negative one as the 64-bit type, as it does not extend the sign. The data block is sent and
// received through protocol2 over an in-memory record stream: no server.

#include <catch2/catch_test_macros.hpp>

#include <clientserver/compressDim.h>
#include <clientserver/compressDimInternal.h>
#include <clientserver/initStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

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

constexpr bool LP64 = sizeof(long) == 8;

// One rank-1 block, one dimension of the given native type (and, when errors is set, error arrays of the same type)
struct Sent {
    std::vector<unsigned char> raw;   // the dimension, as the bytes of the native type
    std::vector<unsigned char> err_hi;
    std::vector<unsigned char> err_lo;
    int type;
    int count;
    DATA_BLOCK block;
    int data[16] = {};
    DIMS* dims;

    template <typename T>
    Sent(int type_, const std::vector<T>& v, const std::vector<T>* errhi = nullptr, const std::vector<T>* errlo = nullptr)
        : type(type_), count(static_cast<int>(v.size()))
    {
        raw.resize(v.size() * sizeof(T));
        memcpy(raw.data(), v.data(), raw.size());
        initDataBlock(&block);
        block.data_type = UDA_TYPE_INT;
        block.data_n = count;
        block.data = reinterpret_cast<char*>(data);
        block.rank = 1;
        dims = static_cast<DIMS*>(calloc(1, sizeof(DIMS)));
        initDimBlock(&dims[0]);
        block.dims = dims;
        dims[0].data_type = type;
        dims[0].dim_n = count;
        dims[0].dim = reinterpret_cast<char*>(raw.data());
        if (errhi != nullptr) {
            err_hi.resize(raw.size());
            memcpy(err_hi.data(), errhi->data(), raw.size());
            dims[0].error_type = type;
            dims[0].errhi = reinterpret_cast<char*>(err_hi.data());
        }
        if (errlo != nullptr) {
            err_lo.resize(raw.size());
            memcpy(err_lo.data(), errlo->data(), raw.size());
            dims[0].errasymmetry = 1;
            dims[0].errlo = reinterpret_cast<char*>(err_lo.data());
        }
    }
    ~Sent() { free(dims); }
    Sent(const Sent&) = delete;
    Sent& operator=(const Sent&) = delete;
};

struct Received {
    int rc = -1;
    int type = 0;
    int error_type = 0;
    int count = 0;
    bool compressed_on_wire = false;
    std::vector<unsigned char> dim;
    std::vector<unsigned char> errhi;
    std::vector<unsigned char> errlo;
    std::vector<char> wire;           // what was sent
};

// Send through protocol2 and receive what the peer of the given version would; leave the sent block as the caller
// had it (the test checks that)
Received through_protocol(Sent& sent, int version, bool compress)
{
    Received out;
    sent.block.client_block.compressDim = compress ? 1 : 0;
    DATA_BLOCK_LIST list{};
    list.count = 1;
    list.data = &sent.block;

    Pipe pipe;
    XDR x;
    make_stream(&x, &pipe, XDR_ENCODE);
    out.rc = protocol2(&x, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, nullptr, nullptr, nullptr, &list, version, nullptr, 0, 0);
    if (out.rc == 0) {
        REQUIRE(xdrrec_endofrecord(&x, 1));
    }
    xdr_destroy(&x);
    out.wire = pipe.bytes;
    if (out.rc != 0) {
        return out;
    }

    XDR y;
    make_stream(&y, &pipe, XDR_DECODE);
    REQUIRE(xdrrec_skiprecord(&y));
    DATA_BLOCK_LIST received{};
    out.rc = protocol2(&y, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_RECEIVE, nullptr, nullptr, nullptr, &received, version, nullptr, 0, 0);
    xdr_destroy(&y);
    if (out.rc == 0 && received.count == 1 && received.data[0].rank == 1) {
        DIMS* d = &received.data[0].dims[0];
        out.compressed_on_wire = d->compressed != 0;
        REQUIRE(expandDim(d) == 0);
        out.type = d->data_type;
        out.error_type = d->error_type;
        out.count = d->dim_n;
        const size_t width = d->data_type == UDA_TYPE_LONG || d->data_type == UDA_TYPE_UNSIGNED_LONG ? sizeof(long) : 8;
        out.dim.assign(reinterpret_cast<unsigned char*>(d->dim), reinterpret_cast<unsigned char*>(d->dim) + width * d->dim_n);
        if (d->errhi != nullptr && d->error_type != UDA_TYPE_UNKNOWN) {
            out.errhi.assign(reinterpret_cast<unsigned char*>(d->errhi), reinterpret_cast<unsigned char*>(d->errhi) + width * d->dim_n);
        }
        if (d->errlo != nullptr && d->errasymmetry) {
            out.errlo.assign(reinterpret_cast<unsigned char*>(d->errlo), reinterpret_cast<unsigned char*>(d->errlo) + width * d->dim_n);
        }
    }
    freeDataBlockList(&received);
    return out;
}

// The two integer types are 64 bits wide where long is, so one reader serves LONG and LONG64 (and the unsigned pair)
template <typename T>
std::vector<T> as_values(const std::vector<unsigned char>& bytes)
{
    std::vector<T> v(bytes.size() / sizeof(T));
    memcpy(v.data(), bytes.data(), v.size() * sizeof(T));
    return v;
}

template <typename T>
std::vector<T> regular(T first, T step, int n)
{
    std::vector<T> v(n);
    for (int i = 0; i < n; ++i) v[i] = static_cast<T>(first + step * static_cast<T>(i));
    return v;
}

const int VERSIONS[] = {10, 11};

// How a LONG array with a negative value is sent to a peer older than 2.10, which reads a LONG without its sign
constexpr int NEGATIVE_FOR_OLD_PEER = LP64 ? UDA_TYPE_LONG64 : UDA_TYPE_INT;

} // namespace

TEST_CASE("signed native long dimensions with values beyond 32 bits arrive intact", "[dim_wide]")
{
    if (!LP64) SKIP("long is 32 bits here: no such value can exist");
    const std::vector<long> epoch_ns = regular<long>(1764633600000000000L, 1024, 6);        // above 2^53: not compressed
    const std::vector<long> above_32 = regular<long>(4294967296L, 1024, 6);                 // 2^32: compressible
    const std::vector<long> irregular = {1L << 40, 5, (1L << 35) + 7, -(1L << 33), 0, 3};
    const std::vector<long> edge_up = {0, 1, 2, 3, static_cast<long>(INT32_MAX) + 1};       // one past 32 bits
    const std::vector<long> edge_down = {0, 1, 2, 3, static_cast<long>(INT32_MIN) - 1};
    const std::vector<long> one_wide_late = {1, 2, 3, 4, 5, 6, 7, 8, 9, 1L << 50};
    const std::vector<long> extremes = {LONG_MIN, -1, 0, 1, LONG_MAX};

    for (const auto* values : {&epoch_ns, &above_32, &irregular, &edge_up, &edge_down, &one_wide_late, &extremes}) {
        for (int version : VERSIONS) {
            for (bool compress : {true, false}) {
                INFO("first " << (*values)[0] << " version " << version << " compression " << compress);
                Sent sent(UDA_TYPE_LONG, *values);
                const auto before = sent.raw;
                Received r = through_protocol(sent, version, compress);
                REQUIRE(r.rc == 0);
                REQUIRE(r.count == static_cast<int>(values->size()));
                CHECK(as_values<long>(r.dim) == *values);
                if (!r.compressed_on_wire) {
                    CHECK(r.type == UDA_TYPE_LONG64);
                }
                // the caller's block is as it was
                CHECK(sent.dims[0].data_type == UDA_TYPE_LONG);
                CHECK(sent.dims[0].compressed == 0);
                CHECK(sent.raw == before);
            }
        }
    }
}

TEST_CASE("unsigned native long dimensions with values beyond 32 bits arrive intact", "[dim_wide]")
{
    if (!LP64) SKIP("long is 32 bits here: no such value can exist");
    const std::vector<unsigned long> epoch_ns = regular<unsigned long>(1764633600000000000UL, 1024, 6);
    const std::vector<unsigned long> above_32 = regular<unsigned long>(4294967296UL, 1024, 6);
    const std::vector<unsigned long> top = regular<unsigned long>(18000000000000000000UL, 1024, 6);   // above 2^63
    const std::vector<unsigned long> irregular = {1UL << 40, 5, (1UL << 35) + 7, 1UL << 33, 0, 3};
    const std::vector<unsigned long> edge_up = {0, 1, 2, 3, static_cast<unsigned long>(UINT32_MAX) + 1};
    const std::vector<unsigned long> one_wide_late = {1, 2, 3, 4, 5, 6, 7, 8, 9, 1UL << 50};
    const std::vector<unsigned long> extremes = {0, 1, UINT32_MAX, static_cast<unsigned long>(UINT32_MAX) + 1, ULONG_MAX};

    for (const auto* values : {&epoch_ns, &above_32, &top, &irregular, &edge_up, &one_wide_late, &extremes}) {
        for (int version : VERSIONS) {
            for (bool compress : {true, false}) {
                INFO("first " << (*values)[0] << " version " << version << " compression " << compress);
                Sent sent(UDA_TYPE_UNSIGNED_LONG, *values);
                const auto before = sent.raw;
                Received r = through_protocol(sent, version, compress);
                REQUIRE(r.rc == 0);
                REQUIRE(r.count == static_cast<int>(values->size()));
                CHECK(as_values<unsigned long>(r.dim) == *values);
                if (!r.compressed_on_wire) {
                    CHECK(r.type == UDA_TYPE_UNSIGNED_LONG64);
                }
                CHECK(sent.dims[0].data_type == UDA_TYPE_UNSIGNED_LONG);
                CHECK(sent.dims[0].compressed == 0);
                CHECK(sent.raw == before);
            }
        }
    }
}

TEST_CASE("native long dimensions that fit 32 bits keep their type", "[dim_wide]")
{
    const std::vector<long> small = {INT32_MIN, -5, 0, 1, 5, 77, 100000, INT32_MAX};
    const std::vector<long> small_regular = regular<long>(100, 10, 8);
    const std::vector<long> negative_regular = regular<long>(-100, -10, 8);
    const std::vector<unsigned long> usmall = {0, 5, 77, 4000000000UL, UINT32_MAX, 12};
    for (int version : VERSIONS) {
        for (bool compress : {true, false}) {
            INFO("version " << version << " compression " << compress);
            for (const auto* values : {&small, &small_regular, &negative_regular}) {
                Sent sent(UDA_TYPE_LONG, *values);
                Received r = through_protocol(sent, version, compress);
                REQUIRE(r.rc == 0);
                const bool old_peer_negative = version < 11 && values == &small;     // the others go as a model or fit
                CHECK(r.type == (old_peer_negative || (version < 11 && !compress && values == &negative_regular)
                                     ? NEGATIVE_FOR_OLD_PEER : UDA_TYPE_LONG));
                if (LP64) CHECK(as_values<long>(r.dim) == *values);
            }
            Sent sent(UDA_TYPE_UNSIGNED_LONG, usmall);
            Received r = through_protocol(sent, version, compress);
            REQUIRE(r.rc == 0);
            CHECK(r.type == UDA_TYPE_UNSIGNED_LONG);
            CHECK(as_values<unsigned long>(r.dim) == usmall);
        }
    }
}

TEST_CASE("native long dimensions that fit 32 bits are written as 4 byte values, as before", "[dim_wide]")
{
    const std::vector<long> v = {5, 7, 100000, 0, 2147483647L};
    const unsigned char bytes[] = {0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x07, 0x00, 0x01, 0x86, 0xa0,
                                   0x00, 0x00, 0x00, 0x00, 0x7f, 0xff, 0xff, 0xff};
    const std::string expected(reinterpret_cast<const char*>(bytes), sizeof(bytes));
    Sent sent(UDA_TYPE_LONG, v);
    Received r = through_protocol(sent, 11, false);
    REQUIRE(r.rc == 0);
    CHECK(std::string(r.wire.begin(), r.wire.end()).find(expected) != std::string::npos);
}

TEST_CASE("explicit 64-bit dimensions are not changed", "[dim_wide]")
{
    const std::vector<int64_t> v = regular<int64_t>(INT64_C(1764633600000000000), 1024, 6);
    const std::vector<uint64_t> u = regular<uint64_t>(UINT64_C(18000000000000000000), 1024, 6);
    for (int version : VERSIONS) {
        for (bool compress : {true, false}) {
            Sent s(UDA_TYPE_LONG64, v);
            Received r = through_protocol(s, version, compress);
            REQUIRE(r.rc == 0);
            CHECK(r.type == UDA_TYPE_LONG64);
            CHECK(as_values<int64_t>(r.dim) == v);
            Sent t(UDA_TYPE_UNSIGNED_LONG64, u);
            r = through_protocol(t, version, compress);
            REQUIRE(r.rc == 0);
            CHECK(r.type == UDA_TYPE_UNSIGNED_LONG64);
            CHECK(as_values<uint64_t>(r.dim) == u);
        }
    }
}

TEST_CASE("native long dimension error arrays with values beyond 32 bits arrive intact", "[dim_wide]")
{
    if (!LP64) SKIP("long is 32 bits here: no such value can exist");
    const std::vector<long> axis = {1, 2, 3, 4, 5};                     // fits: stays a long
    const std::vector<long> errhi = {10, 1L << 40, 12, 13, 14};
    const std::vector<long> errlo = {-(1L << 36), 0, 1, 2, 3};
    for (int version : VERSIONS) {
        for (bool compress : {true, false}) {
            INFO("version " << version << " compression " << compress);
            Sent sent(UDA_TYPE_LONG, axis, &errhi, &errlo);
            Received r = through_protocol(sent, version, compress);
            REQUIRE(r.rc == 0);
            CHECK(r.error_type == UDA_TYPE_LONG64);
            CHECK(as_values<long>(r.dim) == axis);
            CHECK(as_values<long>(r.errhi) == errhi);
            CHECK(as_values<long>(r.errlo) == errlo);
            CHECK(sent.dims[0].error_type == UDA_TYPE_LONG);
        }
    }
    const std::vector<unsigned long> uaxis = {1, 2, 3, 4, 5};
    const std::vector<unsigned long> uhi = {10, 11, 12, 1UL << 33, 14};
    Sent usent(UDA_TYPE_UNSIGNED_LONG, uaxis, &uhi);
    Received r = through_protocol(usent, 11, false);
    REQUIRE(r.rc == 0);
    CHECK(r.error_type == UDA_TYPE_UNSIGNED_LONG64);
    CHECK(as_values<unsigned long>(r.errhi) == uhi);
}

TEST_CASE("an explicit unsigned 64-bit dimension decodes every element of a known wire vector", "[dim_wide]")
{
    // method 2: the values are sent as they are. Words are big endian, high word first, all with a nonzero high word
    // but the last (whose low word is zero).
    // This can only fail where long is 4 bytes (Windows): there the element size the codec passes decides whether the
    // elements overlap. Where long is 8 bytes it passes before and after the fix. The Windows job does not build this
    // test, so the guard for the element size on the other platforms is TestDimXdrStride (dim_xdr_stride.test.cpp).
    const unsigned char wire[] = {0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,    // 0x0000000100000001
                                  0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x02,    // 0xffffffff00000002
                                  0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00};   // 0x0000000300000000
    const std::vector<uint64_t> expected = {UINT64_C(0x0000000100000001), UINT64_C(0xffffffff00000002),
                                            UINT64_C(0x0000000300000000)};

    DATA_BLOCK block;
    initDataBlock(&block);
    block.rank = 1;
    DIMS dims;
    initDimBlock(&dims);
    block.dims = &dims;
    dims.data_type = UDA_TYPE_UNSIGNED_LONG64;
    dims.dim_n = 3;
    dims.compressed = 1;
    dims.method = 2;
    dims.udoms = 3;
    std::vector<uint64_t> offs(3, 0);       // zeroed: an element that is not written stays zero
    dims.offs = reinterpret_cast<char*>(offs.data());

    std::vector<char> bytes(wire, wire + sizeof(wire));
    XDR x;
    xdrmem_create(&x, bytes.data(), static_cast<u_int>(bytes.size()), XDR_DECODE);
    REQUIRE(xdr_data_dim2(&x, &block));
    xdr_destroy(&x);
    CHECK(offs == expected);
}

TEST_CASE("negative native long dimension errors are sent to an older peer as a type that keeps the sign", "[dim_wide]")
{
    const std::vector<long> axis = {1, 2, 4, 8, 16};
    const std::vector<long> positive = {1, 2, 3, 4, 5};
    const std::vector<long> negative = {1, 2, -3, 4, 5};
    for (int version : VERSIONS) {
        for (const auto* errlo : {&positive, &negative}) {
            for (const auto* errhi : {&positive, &negative}) {
                INFO("version " << version);
                Sent sent(UDA_TYPE_LONG, axis, errhi, errlo);
                Received r = through_protocol(sent, version, true);
                REQUIRE(r.rc == 0);
                const bool any_negative = errhi == &negative || errlo == &negative;
                CHECK(r.type == UDA_TYPE_LONG);
                CHECK(r.error_type == (version < 11 && any_negative ? NEGATIVE_FOR_OLD_PEER : UDA_TYPE_LONG));
                if (LP64) CHECK(as_values<long>(r.errhi) == *errhi);
                if (LP64) CHECK(as_values<long>(r.errlo) == *errlo);
                CHECK(sent.dims[0].error_type == UDA_TYPE_LONG);
            }
        }
    }
}

TEST_CASE("a model with negative native long arrays is expanded for an older peer", "[dim_wide]")
{
    for (int method : {1, 2, 3}) {
        for (long first : {-5L, 5L}) {
            const std::vector<long> values = {first, first + 2, first + 4, first + 6};
            std::vector<long> offs = {first, first + 4};
            std::vector<long> ints = {2, 2};
            std::vector<int> sams = {2, 2};
            unsigned int domains = 2;
            if (method == 2) {
                offs = values;
                domains = 4;
            } else if (method == 3) {
                domains = 4;
            }
            for (int version : VERSIONS) {
                INFO("method " << method << " first " << first << " version " << version);
                Sent sent(UDA_TYPE_LONG, values);
                DIMS& dim = sent.dims[0];
                dim.compressed = 1;
                dim.method = method;
                dim.udoms = domains;
                dim.sams = sams.data();
                dim.offs = reinterpret_cast<char*>(offs.data());
                dim.ints = method == 2 ? nullptr : reinterpret_cast<char*>(ints.data());
                Received r = through_protocol(sent, version, true);
                REQUIRE(r.rc == 0);
                const bool expanded = version < 11 && first < 0;
                CHECK(r.compressed_on_wire == !expanded);
                CHECK(r.type == (expanded ? NEGATIVE_FOR_OLD_PEER : UDA_TYPE_LONG));
                if (LP64) CHECK(as_values<long>(r.dim) == values);
                CHECK(dim.data_type == UDA_TYPE_LONG);
                CHECK(dim.offs == reinterpret_cast<char*>(offs.data()));
            }
        }
    }
}

// The arrays of a native long dimension on the wire are decoded with their sign by this release whatever the version, so
// only a look at the bytes shows what an older peer would read: without the sign, -5 is 4294967291.
TEST_CASE("a negative native long dimension reaches an older peer as 64-bit values", "[dim_wide]")
{
    if (!LP64) SKIP("long is 32 bits here: sent as INT");
    const std::string minus_five_64("\xff\xff\xff\xff\xff\xff\xff\xfb", 8);
    const std::string minus_five_32("\x00\x00\x00\x03\xff\xff\xff\xfb", 8);       // after a 3
    for (bool compress : {true, false}) {
        Sent sent(UDA_TYPE_LONG, std::vector<long>{3, -5, 100});
        const Received to_old = through_protocol(sent, 10, compress);
        const Received to_new = through_protocol(sent, 11, compress);
        const std::string old_wire(to_old.wire.begin(), to_old.wire.end());
        const std::string new_wire(to_new.wire.begin(), to_new.wire.end());
        CHECK(old_wire.find(minus_five_64) != std::string::npos);
        CHECK(new_wire.find(minus_five_64) == std::string::npos);
        CHECK(new_wire.find(minus_five_32) != std::string::npos);
    }
}
