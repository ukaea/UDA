// UDA_TYPE_LONG and UDA_TYPE_UNSIGNED_LONG have 32 bits on the wire. A value that they cannot carry with certainty is sent
// under another type code, and is refused when it arrives as a LONG from an older peer. Data, error and put arrays go
// through protocol2 and through protocol (older clients) over an in-memory record stream: no server.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/nativeLong.h>
#include <clientserver/protocol.h>
#include <clientserver/socketIO.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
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

constexpr int VERSION = 11;
constexpr int LEGACY_VERSION = 6;
constexpr bool LP64 = sizeof(long) == 8;

constexpr int64_t MAX32 = (int64_t{1} << 31) - 1;

// protocol2, or protocol, which reads and writes one record itself
struct Route {
    bool legacy;

    int send(Pipe& pipe, int id, void* what) const
    {
        XDR x;
        make_stream(&x, &pipe, XDR_ENCODE);
        const int rc = legacy ? protocol(&x, id, XDR_SEND, nullptr, nullptr, nullptr, what, LEGACY_VERSION, nullptr, nullptr, 0, 0)
                              : protocol2(&x, id, XDR_SEND, nullptr, nullptr, nullptr, what, VERSION, nullptr, 0, 0);
        if (!legacy) {
            REQUIRE(xdrrec_endofrecord(&x, 1));
        }
        xdr_destroy(&x);
        return rc;
    }
    int receive(Pipe& pipe, int id, void* what) const
    {
        XDR x;
        make_stream(&x, &pipe, XDR_DECODE);
        if (!legacy) {
            REQUIRE(xdrrec_skiprecord(&x));
        }
        const int rc = legacy ? protocol(&x, id, XDR_RECEIVE, nullptr, nullptr, nullptr, what, LEGACY_VERSION, nullptr, nullptr, 0, 0)
                              : protocol2(&x, id, XDR_RECEIVE, nullptr, nullptr, nullptr, what, VERSION, nullptr, 0, 0);
        in_step = xdrrec_eof(&x) && pipe.rd == pipe.bytes.size();
        xdr_destroy(&x);
        return rc;
    }
    mutable bool in_step = false; // everything sent was read
};

// The arrays that share the rules
enum class Where { Data, Errors, LowerErrors, Put };

struct Result {
    int rc;
    int type;
    std::vector<int64_t> values; // unsigned values keep their bits
    int sent_type_after;         // the caller's type code after the send
    bool in_step;
};

std::vector<int64_t> read(int type, const char* data, size_t n)
{
    std::vector<int64_t> out(n);
    for (size_t i = 0; i < n; ++i) {
        switch (type) {
            case UDA_TYPE_LONG: out[i] = reinterpret_cast<const long*>(data)[i]; break;
            case UDA_TYPE_UNSIGNED_LONG: out[i] = static_cast<int64_t>(reinterpret_cast<const unsigned long*>(data)[i]); break;
            case UDA_TYPE_INT: out[i] = reinterpret_cast<const int*>(data)[i]; break;
            case UDA_TYPE_LONG64:
            case UDA_TYPE_UNSIGNED_LONG64: out[i] = reinterpret_cast<const int64_t*>(data)[i]; break;
            default: FAIL("type " << type);
        }
    }
    return out;
}

// Sends an array of native longs. old_sender writes it as releases before 2.10.1 did: as LONG, whatever the values.
Result transfer(Route route, Where where, int type, const std::vector<int64_t>& values, bool old_sender = false)
{
    const int n = static_cast<int>(values.size());
    std::vector<long> longs(values.begin(), values.end());
    const std::vector<long> original = longs;
    std::vector<int> plain(values.size(), 1);
    std::vector<long> small(values.size(), 2);
    Pipe pipe;
    Result out{};

    if (where == Where::Put) {
        PUTDATA_BLOCK block;
        initIdamPutDataBlock(&block);
        block.data_type = type;
        block.count = n;
        block.data = reinterpret_cast<char*>(longs.data());
        PUTDATA_BLOCK_LIST list{};
        list.blockCount = 1;
        list.putDataBlock = &block;
        if (old_sender) {
            XDR x;
            make_stream(&x, &pipe, XDR_ENCODE);
            REQUIRE(xdr_u_int(&x, &list.blockCount));
            REQUIRE(xdr_putdata_block1(&x, &block));
            REQUIRE(xdr_putdata_block2(&x, &block));
            REQUIRE(xdrrec_endofrecord(&x, 1));
            xdr_destroy(&x);
        } else {
            REQUIRE(route.send(pipe, UDA_PROTOCOL_PUTDATA_BLOCK_LIST, &list) == 0);
        }
        CHECK(longs == original);
        out.sent_type_after = block.data_type;

        PUTDATA_BLOCK_LIST received;
        initPutDataBlockList(&received);
        out.rc = route.receive(pipe, UDA_PROTOCOL_PUTDATA_BLOCK_LIST, &received);
        REQUIRE(received.blockCount == 1);
        out.type = received.putDataBlock[0].data_type;
        if (out.rc == 0) {
            out.values = read(out.type, received.putDataBlock[0].data, values.size());
        }
        freePutDataBlockList(&received);
        out.in_step = route.in_step;
        return out;
    }

    DATA_BLOCK block;
    initDataBlock(&block);
    block.data_n = n;
    block.data_type = UDA_TYPE_INT;
    block.data = reinterpret_cast<char*>(plain.data());
    int* sent_type = &block.error_type;
    if (where == Where::Data) {
        sent_type = &block.data_type;
        block.data = reinterpret_cast<char*>(longs.data());
    } else if (where == Where::Errors) {
        block.errhi = reinterpret_cast<char*>(longs.data());
    } else {
        block.errasymmetry = 1;
        block.errhi = reinterpret_cast<char*>(small.data());
        block.errlo = reinterpret_cast<char*>(longs.data());
    }
    *sent_type = type;

    DATA_BLOCK_LIST list{};
    list.count = 1;
    list.data = &block;
    // protocol takes the block itself
    void* what = route.legacy ? static_cast<void*>(&block) : static_cast<void*>(&list);
    const int version = route.legacy ? LEGACY_VERSION : VERSION;
    if (old_sender) {
        XDR x;
        make_stream(&x, &pipe, XDR_ENCODE);
        if (!route.legacy) {
            REQUIRE(xdr_data_block_list(&x, &list, version));
        }
        REQUIRE(xdr_data_block1(&x, &block, version));
        REQUIRE(xdr_data_block2(&x, &block, version));
        if (where != Where::Data) {
            REQUIRE(xdr_data_block3(&x, &block));
            REQUIRE(xdr_data_block4(&x, &block));
        }
        REQUIRE(xdrrec_endofrecord(&x, 1));
        xdr_destroy(&x);
    } else {
        REQUIRE(route.send(pipe, UDA_PROTOCOL_DATA_BLOCK_LIST, what) == 0);
    }
    CHECK(longs == original);
    out.sent_type_after = *sent_type;

    DATA_BLOCK single;
    initDataBlock(&single);
    DATA_BLOCK_LIST received{};
    out.rc = route.receive(pipe, UDA_PROTOCOL_DATA_BLOCK_LIST, route.legacy ? static_cast<void*>(&single) : static_cast<void*>(&received));
    const DATA_BLOCK& got = route.legacy ? single : received.data[0];
    out.type = where == Where::Data ? got.data_type : got.error_type;
    if (out.rc == 0) {
        const char* bytes = where == Where::Data ? got.data : where == Where::Errors ? got.errhi : got.errlo;
        out.values = read(out.type, bytes, values.size());
        if (where == Where::LowerErrors) {
            CHECK(read(out.type, got.errhi, values.size()) == std::vector<int64_t>(values.size(), 2));
        }
    }
    if (route.legacy) {
        freeDataBlock(&single);
    } else {
        freeDataBlockList(&received);
    }
    out.in_step = route.in_step;
    return out;
}

const char* name(Where where)
{
    switch (where) {
        case Where::Data: return "data";
        case Where::Errors: return "errors";
        case Where::LowerErrors: return "lower errors";
        default: return "put";
    }
}

} // namespace

TEST_CASE("a native long array arrives as it was sent, and keeps its type if it can", "[native_long]")
{
    const Route route{GENERATE(false, true)};
    const Where where = GENERATE(Where::Data, Where::Errors, Where::LowerErrors, Where::Put);
    CAPTURE(route.legacy, name(where));

    struct Case { int type; int64_t value; int wire_type; };
    std::vector<Case> cases = {
        {UDA_TYPE_LONG, 0, UDA_TYPE_LONG},
        {UDA_TYPE_LONG, MAX32, UDA_TYPE_LONG},
        {UDA_TYPE_LONG, -1, LP64 ? UDA_TYPE_LONG64 : UDA_TYPE_INT},
        {UDA_TYPE_LONG, -MAX32 - 1, LP64 ? UDA_TYPE_LONG64 : UDA_TYPE_INT},
        {UDA_TYPE_UNSIGNED_LONG, MAX32, UDA_TYPE_UNSIGNED_LONG},
    };
    if (LP64) {
        for (int64_t value : {MAX32 + 1, 2 * MAX32 + 1, 2 * MAX32 + 2, std::numeric_limits<int64_t>::max(),
                              std::numeric_limits<int64_t>::min()}) {
            cases.push_back({UDA_TYPE_LONG, value, UDA_TYPE_LONG64});
        }
        cases.push_back({UDA_TYPE_UNSIGNED_LONG, MAX32 + 1, UDA_TYPE_UNSIGNED_LONG});
        cases.push_back({UDA_TYPE_UNSIGNED_LONG, 2 * MAX32 + 1, UDA_TYPE_UNSIGNED_LONG});
        cases.push_back({UDA_TYPE_UNSIGNED_LONG, 2 * MAX32 + 2, UDA_TYPE_UNSIGNED_LONG64});
        cases.push_back({UDA_TYPE_UNSIGNED_LONG, -1, UDA_TYPE_UNSIGNED_LONG64}); // 2^64 - 1
    }
    for (const auto& c : cases) {
        CAPTURE(c.type, c.value);
        const std::vector<int64_t> values = {5, 6, c.value};
        const Result result = transfer(route, where, c.type, values);
        CHECK(result.rc == 0);
        CHECK(result.type == c.wire_type);
        CHECK(result.values == values);
        CHECK(result.sent_type_after == c.type);
        CHECK(result.in_step);
    }
}

TEST_CASE("an uncertain LONG from an older sender is refused, not guessed", "[native_long]")
{
    const Route route{GENERATE(false, true)};
    const Where where = GENERATE(Where::Data, Where::Errors, Where::LowerErrors, Where::Put);
    CAPTURE(route.legacy, name(where));

    std::vector<int64_t> uncertain = {-1, -MAX32 - 1};
    if (LP64) {
        uncertain.push_back(MAX32 + 1);
        uncertain.push_back(2 * MAX32 + 1);
    }
    for (int64_t value : uncertain) {
        CAPTURE(value);
        const Result result = transfer(route, where, UDA_TYPE_LONG, {5, 6, value}, true);
        CHECK(result.rc == UDA_AMBIGUOUS_LONG);
        CHECK(result.in_step);
    }

    const std::vector<int64_t> certain = {0, 5, MAX32};
    const Result ordinary = transfer(route, where, UDA_TYPE_LONG, certain, true);
    CHECK(ordinary.rc == 0);
    CHECK(ordinary.type == UDA_TYPE_LONG);
    CHECK(ordinary.values == certain);

    if (LP64) {
        const std::vector<int64_t> large = {0, MAX32 + 1, 2 * MAX32 + 1};
        const Result result = transfer(route, where, UDA_TYPE_UNSIGNED_LONG, large, true);
        CHECK(result.rc == 0);
        CHECK(result.type == UDA_TYPE_UNSIGNED_LONG);
        CHECK(result.values == large);
    }
}

TEST_CASE("an ordinary native long array has the wire bytes it always had", "[native_long]")
{
    std::vector<long> longs = {0, 5, static_cast<long>(MAX32)};
    DATA_BLOCK block;
    initDataBlock(&block);
    block.data_type = UDA_TYPE_LONG;
    block.data_n = 3;
    block.data = reinterpret_cast<char*>(longs.data());
    DATA_BLOCK_LIST list{};
    list.count = 1;
    list.data = &block;

    Pipe now;
    REQUIRE(Route{false}.send(now, UDA_PROTOCOL_DATA_BLOCK_LIST, &list) == 0);

    Pipe before;
    XDR x;
    make_stream(&x, &before, XDR_ENCODE);
    REQUIRE(xdr_data_block_list(&x, &list, VERSION));
    REQUIRE(xdr_data_block1(&x, &block, VERSION));
    REQUIRE(xdr_data_block2(&x, &block, VERSION));
    REQUIRE(xdrrec_endofrecord(&x, 1));
    xdr_destroy(&x);
    CHECK(now.bytes == before.bytes);
}

TEST_CASE("the rules for a peer whose long has 4 bytes", "[native_long]")
{
    const auto bytes = [](const std::vector<int32_t>& v) { return reinterpret_cast<const char*>(v.data()); };
    const std::vector<int32_t> ordinary = {0, 5, INT32_MAX};
    const std::vector<int32_t> negative = {0, 5, -1};

    CHECK(uda::nativeLongSendType(UDA_TYPE_LONG, bytes(ordinary), nullptr, 3, 4) == UDA_TYPE_LONG);
    CHECK(uda::nativeLongSendType(UDA_TYPE_LONG, bytes(negative), nullptr, 3, 4) == UDA_TYPE_INT);
    CHECK(uda::nativeLongSendType(UDA_TYPE_LONG, bytes(ordinary), bytes(negative), 3, 4) == UDA_TYPE_INT);
    CHECK(uda::nativeLongSendType(UDA_TYPE_UNSIGNED_LONG, bytes(negative), nullptr, 3, 4) == UDA_TYPE_UNSIGNED_LONG);

    // It cannot know whether an older sender's long had 4 bytes too, so it refuses the same arrays
    CHECK_FALSE(uda::isAmbiguousLong(UDA_TYPE_LONG, bytes(ordinary), 3, 4));
    CHECK(uda::isAmbiguousLong(UDA_TYPE_LONG, bytes(negative), 3, 4));
    CHECK_FALSE(uda::isAmbiguousLong(UDA_TYPE_UNSIGNED_LONG, bytes(negative), 3, 4));
}
