// The extended get-batch reply (docs/protocol/protocol-11.md), written with the server's own writers (protocol.h:
// the data block list, sendBatchMetadataSlot) and decoded by the client, over an in-memory record stream: no server.
// test/plugins (TESTPLUGIN [batch]) checks the real pair end to end.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <client/detail/batchReply.h>
#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/nativeLong.h>
#include <clientserver/protocol.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>
#include <logging/logging.h>
#include <structures/struct.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr int V11 = 11;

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

struct Item {
    int errcode = 0;      // != 0: a failed request
    int value = 0;        // the data of a successful one
    bool data_on_error = false; // malformed: a failed block that still carries data
    int present = -1;     // metadata slot: -1 follows errcode == 0; 0 or 1 forces it
    int error_params = 0; // number of error model parameters
};

// What reportToClient writes after the server block of a successful batch reply
void encode_reply(Pipe& pipe, std::vector<Item> items, bool get_meta, int list_count = -1)
{
    std::vector<int> values(items.size());
    std::vector<DATA_BLOCK> blocks(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        initDataBlock(&blocks[i]);
        blocks[i].errcode = items[i].errcode;
        if (items[i].errcode != 0) {
            snprintf(blocks[i].error_msg, sizeof(blocks[i].error_msg), "request %zu failed", i);
        }
        if (items[i].errcode == 0 || items[i].data_on_error) {
            values[i] = items[i].value;
            blocks[i].data_type = UDA_TYPE_INT;
            blocks[i].data_n = 1;
            blocks[i].rank = 0;
            blocks[i].data = reinterpret_cast<char*>(&values[i]);
            blocks[i].error_param_n = items[i].error_params;
        }
    }
    DATA_BLOCK_LIST list{};
    list.count = list_count >= 0 ? list_count : static_cast<int>(blocks.size());
    list.data = blocks.data();

    XDR x;
    make_stream(&x, &pipe, XDR_ENCODE);
    REQUIRE(protocol2(&x, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, nullptr, nullptr, nullptr, &list, V11, nullptr, 0, 0) == 0);
    if (get_meta) {
        // The server's own writer, slot by slot so that a malformed slot can be made
        for (size_t i = 0; i < items.size(); ++i) {
            const bool present = items[i].present >= 0 ? items[i].present != 0 : items[i].errcode == 0;
            METADATA_BLOCK meta{};
            meta.data_source.source_id = 100 + static_cast<int>(i);
            REQUIRE(sendBatchMetadataSlot(&x, present, &meta, nullptr, nullptr, V11, nullptr, 0) == 0);
        }
    }
    REQUIRE(xdrrec_endofrecord(&x, 1));
    xdr_destroy(&x);
}

struct Decoded {
    int rc;
    std::vector<int> handles;
};

Decoded decode_reply(Pipe& pipe, int num_requests, bool collect, bool get_meta, int* failed_index = nullptr)
{
    XDR x;
    make_stream(&x, &pipe, XDR_DECODE);
    REQUIRE(xdrrec_skiprecord(&x));
    REQUEST_BLOCK request_block{};
    request_block.num_requests = num_requests;
    LOGSTRUCTLIST log_struct_list{};
    Decoded out;
    out.handles.assign(num_requests, -1);
    out.rc = receiveBatchResults(&x, &request_block, collect, get_meta, udaClientFlags(), &log_struct_list, 0, 0, V11,
                                 out.handles, failed_index);
    xdr_destroy(&x);
    return out;
}

void release(Decoded& d)
{
    for (int h : d.handles) {
        if (h >= 0) udaFree(h);
    }
}

} // namespace

TEST_CASE("batch reply: collect with a failed request, per-request metadata", "[batch_reply]")
{
    Pipe pipe;
    encode_reply(pipe, {{0, 11}, {7, 0}, {0, 33}}, true);
    auto d = decode_reply(pipe, 3, true, true);
    REQUIRE(d.rc == 0);
    for (int h : d.handles) REQUIRE(h >= 0);

    CHECK(getIdamErrorCode(d.handles[0]) == 0);
    CHECK(getIdamErrorCode(d.handles[1]) == 7);
    CHECK(std::string(getIdamErrorMsg(d.handles[1])) == "request 1 failed");
    CHECK(getIdamErrorCode(d.handles[2]) == 0);
    CHECK(getIdamDataNum(d.handles[1]) == 0);
    CHECK(*reinterpret_cast<int*>(getIdamData(d.handles[0])) == 11);
    CHECK(*reinterpret_cast<int*>(getIdamData(d.handles[2])) == 33);
    // each request has its own metadata; the failed one has none
    REQUIRE(getIdamDataBlock(d.handles[0])->data_source != nullptr);
    CHECK(getIdamDataBlock(d.handles[0])->data_source->source_id == 100);
    REQUIRE(getIdamDataBlock(d.handles[2])->data_source != nullptr);
    CHECK(getIdamDataBlock(d.handles[2])->data_source->source_id == 102);
    CHECK(getIdamDataBlock(d.handles[1])->data_source == nullptr);
    release(d);
}

TEST_CASE("batch reply: without get_meta no metadata slots follow", "[batch_reply]")
{
    Pipe pipe;
    encode_reply(pipe, {{0, 1}, {0, 2}}, false);
    auto d = decode_reply(pipe, 2, false, false);
    REQUIRE(d.rc == 0);
    CHECK(*reinterpret_cast<int*>(getIdamData(d.handles[1])) == 2);
    release(d);
}

TEST_CASE("batch reply: malformed replies are refused and leave no handle", "[batch_reply]")
{
    SECTION("fewer blocks than requests") {
        Pipe pipe;
        encode_reply(pipe, {{0, 1}, {0, 2}}, false);
        auto d = decode_reply(pipe, 3, false, false);
        CHECK(d.rc != 0);
        for (int h : d.handles) CHECK(h == -1);
    }
    SECTION("more blocks than requests") {
        Pipe pipe;
        encode_reply(pipe, {{0, 1}, {0, 2}, {0, 3}}, false);
        auto d = decode_reply(pipe, 2, false, false);
        CHECK(d.rc != 0);
        for (int h : d.handles) CHECK(h == -1);
    }
    SECTION("a failed block in a raise reply, which has none") {
        Pipe pipe;
        encode_reply(pipe, {{0, 1}, {7, 0}}, false);
        auto d = decode_reply(pipe, 2, false, false);
        CHECK(d.rc == UDA_PROTOCOL_ERROR_2);
        for (int h : d.handles) CHECK(h == -1);
    }
    SECTION("a failed block that carries data, even when collecting") {
        Pipe pipe;
        Item bad{7, 5, true};
        encode_reply(pipe, {{0, 1}, bad}, false);
        auto d = decode_reply(pipe, 2, true, false);
        CHECK(d.rc == UDA_PROTOCOL_ERROR_2);
        for (int h : d.handles) CHECK(h == -1);
    }
    SECTION("a metadata slot present for a failed request") {
        Pipe pipe;
        Item bad{7, 0, false, 1};
        encode_reply(pipe, {{0, 1}, bad}, true);
        auto d = decode_reply(pipe, 2, true, true);
        CHECK(d.rc != 0);
        for (int h : d.handles) CHECK(h == -1);
    }
    SECTION("a metadata slot absent for a successful request") {
        Pipe pipe;
        Item bad{0, 3, false, 0};
        encode_reply(pipe, {{0, 1}, bad}, true);
        auto d = decode_reply(pipe, 2, true, true);
        CHECK(d.rc != 0);
        for (int h : d.handles) CHECK(h == -1);
    }
    SECTION("a reply that stops short") {
        Pipe pipe;
        encode_reply(pipe, {{0, 1}, {0, 2}}, true);
        pipe.bytes.resize(pipe.bytes.size() / 2);
        auto d = decode_reply(pipe, 2, false, true);
        CHECK(d.rc != 0);
        for (int h : d.handles) CHECK(h == -1);
    }
}

namespace {

struct IndexRead {
    int index;
    bool desynchronised;
    std::string log; // what the client logged at warning level
};

IndexRead read_index(const std::vector<int>& sent, int num_requests, bool collect)
{
    Pipe pipe;
    XDR out;
    make_stream(&out, &pipe, XDR_ENCODE);
    for (int value : sent) {
        REQUIRE(sendBatchFailureIndex(&out, value) == 0); // the server's writer
    }
    REQUIRE(xdrrec_endofrecord(&out, 1));
    xdr_destroy(&out);

    FILE* file = tmpfile();
    REQUIRE(file != nullptr);
    const LOG_LEVEL level = udaGetLogLevel();
    udaSetLogLevel(UDA_LOG_WARN);
    udaSetLogFile(UDA_LOG_WARN, file);

    XDR in;
    make_stream(&in, &pipe, XDR_DECODE);
    REQUIRE(xdrrec_skiprecord(&in));
    IndexRead r{};
    r.index = readBatchFailureIndex(&in, num_requests, collect, &r.desynchronised);
    xdr_destroy(&in);

    udaSetLogLevel(level);
    udaSetLogFile(UDA_LOG_WARN, nullptr);
    fflush(file);
    rewind(file);
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), file)) > 0) r.log.append(buf, n);
    fclose(file);
    return r;
}

} // namespace

TEST_CASE("batch reply: a result with an uncertain LONG is a failed request", "[batch_reply]")
{
    // Written as a server before 2.10.1 does: a negative value under the type code LONG
    const bool get_meta = GENERATE(false, true);
    CAPTURE(get_meta);
    long values[3] = {11, -5, 33};
    DATA_BLOCK blocks[3];
    DATA_BLOCK_LIST list{};
    list.count = 3;
    list.data = blocks;
    Pipe pipe;
    XDR x;
    make_stream(&x, &pipe, XDR_ENCODE);
    REQUIRE(xdr_data_block_list(&x, &list, V11));
    for (int i = 0; i < 3; ++i) {
        initDataBlock(&blocks[i]);
        blocks[i].data_type = UDA_TYPE_LONG;
        blocks[i].data_n = 1;
        blocks[i].data = reinterpret_cast<char*>(&values[i]);
        REQUIRE(xdr_data_block1(&x, &blocks[i], V11));
        REQUIRE(xdr_data_block2(&x, &blocks[i], V11));
    }
    for (int i = 0; get_meta && i < 3; ++i) {
        METADATA_BLOCK meta{};
        meta.data_source.source_id = 100 + i;
        REQUIRE(sendBatchMetadataSlot(&x, true, &meta, nullptr, nullptr, V11, nullptr, 0) == 0);
    }
    REQUIRE(xdrrec_endofrecord(&x, 1));
    xdr_destroy(&x);

    SECTION("collect: only that request fails") {
        auto d = decode_reply(pipe, 3, true, get_meta);
        REQUIRE(d.rc == 0);
        CHECK(getIdamErrorCode(d.handles[0]) == 0);
        CHECK(*reinterpret_cast<long*>(getIdamData(d.handles[0])) == 11);
        CHECK(getIdamErrorCode(d.handles[2]) == 0);
        CHECK(*reinterpret_cast<long*>(getIdamData(d.handles[2])) == 33);

        CHECK(getIdamErrorCode(d.handles[1]) == UDA_AMBIGUOUS_LONG);
        CHECK(std::string(getIdamErrorMsg(d.handles[1])).find("server version 2.10.1 or later is required") != std::string::npos);
        const DATA_BLOCK* refused = getIdamDataBlock(d.handles[1]);
        CHECK(refused->data == nullptr);
        CHECK(refused->data_n == 0);
        CHECK(refused->data_source == nullptr);
        if (get_meta) {
            CHECK(getIdamDataBlock(d.handles[2])->data_source->source_id == 102);
        }
        release(d);
    }
    SECTION("raise: the call fails and names the request") {
        int failed_index = -1;
        initUdaErrorStack();
        auto d = decode_reply(pipe, 3, false, get_meta, &failed_index);
        CHECK(d.rc == UDA_AMBIGUOUS_LONG);
        CHECK(failed_index == 1);
        for (int h : d.handles) CHECK(h == -1);
        CHECK(udaNumErrors() == 1);
        initUdaErrorStack();
    }
}

TEST_CASE("batch error reply: the failure index is validated", "[batch_reply]")
{
    // Valid: attributed, nothing logged, the stream is in step
    for (auto [sent, n] : {std::pair{2, 3}, {0, 1}, {-1, 3}}) {
        auto r = read_index({sent}, n, false);
        CHECK(r.index == sent);
        CHECK(!r.desynchronised);
        CHECK(r.log.empty());
    }
    {
        auto r = read_index({-1}, 3, true);
        CHECK(r.index == -1);
        CHECK(r.log.empty());
    }

    SECTION("an index out of range is logged as a protocol violation, and the error stands unattributed") {
        for (int sent : {-2, 4, 100}) {
            CAPTURE(sent);
            auto r = read_index({sent}, 3, false);
            CHECK(r.index == -1);
            CHECK(!r.desynchronised); // out of step by an unknown amount is not proven by this alone
            CHECK(r.log.find("Protocol violation") != std::string::npos);
            CHECK(r.log.find("failure index") != std::string::npos);
        }
    }
    SECTION("collect never attributes a failure to a request") {
        auto r = read_index({1}, 3, true);
        CHECK(r.index == -1);
        CHECK(!r.desynchronised);
        CHECK(r.log.find("Protocol violation") != std::string::npos);
    }
    SECTION("an index equal to the request count is the data block count: the stream is out of step") {
        for (bool collect : {false, true}) {
            auto r = read_index({3}, 3, collect);
            CHECK(r.index == -1);
            CHECK(r.desynchronised);
            CHECK(r.log.find("Protocol violation") != std::string::npos);
        }
    }
    SECTION("an unreadable index is a violation and the stream cannot be trusted") {
        auto r = read_index({}, 3, false);
        CHECK(r.index == -1);
        CHECK(r.desynchronised);
        CHECK(r.log.find("Protocol violation") != std::string::npos);
    }
}

// Sends one block as a single-request reply, and gives the handle the client makes of it
static int receive_block(DATA_BLOCK& block)
{
    Pipe pipe;
    XDR x;
    make_stream(&x, &pipe, XDR_ENCODE);
    DATA_BLOCK_LIST list{};
    list.count = 1;
    list.data = &block;
    REQUIRE(protocol2(&x, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, nullptr, nullptr, nullptr, &list, V11, nullptr, 0, 0) == 0);
    REQUIRE(xdrrec_endofrecord(&x, 1));
    xdr_destroy(&x);
    auto d = decode_reply(pipe, 1, false, false);
    REQUIRE(d.rc == 0);
    REQUIRE(d.handles[0] >= 0);
    return d.handles[0];
}

TEST_CASE("a dimension without lower errors does not share those of the one before", "[errors]")
{
    double data[] = {1, 2, 3, 4};
    float coordinates[] = {5, 7}, upper[] = {1, 2}, lower[] = {3, 4};
    DIMS dims[2];
    for (DIMS& dim : dims) {
        initDimBlock(&dim);
        dim.dim = reinterpret_cast<char*>(coordinates);
        dim.dim_n = 2;
        dim.data_type = UDA_TYPE_FLOAT;
        dim.error_type = UDA_TYPE_FLOAT;
        dim.errhi = reinterpret_cast<char*>(upper);
    }
    dims[0].errasymmetry = 1;
    dims[0].errlo = reinterpret_cast<char*>(lower);
    DATA_BLOCK block;
    initDataBlock(&block);
    block.data = reinterpret_cast<char*>(data);
    block.data_n = 4;
    block.data_type = UDA_TYPE_DOUBLE;
    block.rank = 2;
    block.dims = dims;

    const int h = receive_block(block);
    CHECK(getIdamDimBlock(h, 0)->errlo != nullptr);
    CHECK(getIdamDimBlock(h, 1)->errlo == nullptr);
    udaFree(h);
}

TEST_CASE("batch reply: an invalid error model is refused with an error that says so", "[batch_reply][error_model]")
{
    Item invalid{0, 22};
    invalid.error_params = MAXERRPARAMS + 1;
    Pipe pipe;
    encode_reply(pipe, {{0, 11}, invalid}, false);
    closeUdaError();
    auto d = decode_reply(pipe, 2, true, false);
    UDA_ERROR_STACK errors{};
    concatUdaError(&errors);
    closeUdaError();
    CHECK(d.rc == UDA_INVALID_ERROR_MODEL);
    REQUIRE(errors.nerrors == 1);
    CHECK(errors.idamerror[0].code == UDA_INVALID_ERROR_MODEL);
    CHECK(std::string(errors.idamerror[0].msg).find("invalid error model") != std::string::npos);
    CHECK(std::string(errors.idamerror[0].msg).find("upgrade the server or correct its plugin") != std::string::npos);
    for (int h : d.handles) CHECK(h == -1);
}

namespace {

struct WithLong
{
    int before;
    long long value;
    int after;
};

COMPOUNDFIELD plain_field(const char* name, const char* type, int atomictype, int size, size_t offset)
{
    COMPOUNDFIELD f;
    initCompoundField(&f);
    std::strcpy(f.name, name);
    std::strcpy(f.type, type);
    f.atomictype = atomictype;
    f.count = 1;
    f.size = size;
    f.offset = static_cast<int>(offset);
    f.alignment = getalignmentof(type);
    return f;
}

// A reply with a structure for each request, as a server on Linux sends it. The field of those in `is_unsigned` is
// unsigned long long: sent as long long, which has the same bytes, and changed in the definition that was sent
void encode_structures(Pipe& pipe, const std::vector<bool>& is_unsigned)
{
    const int n = static_cast<int>(is_unsigned.size());
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    USERDEFINEDTYPELIST* types = nullptr;
    getInitialUserDefinedTypeList(&types);
    USERDEFINEDTYPE type;
    initUserDefinedType(&type);
    std::strcpy(type.name, "WITHLONG");
    type.size = sizeof(WithLong);
    addCompoundField(&type, plain_field("before", "int", UDA_TYPE_INT, sizeof(int), offsetof(WithLong, before)));
    addCompoundField(&type, plain_field("value", "long long", UDA_TYPE_LONG64, 8, offsetof(WithLong, value)));
    addCompoundField(&type, plain_field("after", "int", UDA_TYPE_INT, sizeof(int), offsetof(WithLong, after)));
    addUserDefinedType(types, type);

    std::vector<DATA_BLOCK> blocks(n);
    for (int i = 0; i < n; ++i) {
        auto* data = static_cast<WithLong*>(malloc(sizeof(WithLong)));    // freed with the log
        *data = {10 + i, 20 + i, 30 + i};
        addMalloc(&mallocs, data, 1, sizeof(WithLong), "WITHLONG");
        initDataBlock(&blocks[i]);
        blocks[i].data_type = UDA_TYPE_COMPOUND;
        blocks[i].data_n = 1;
        blocks[i].data = reinterpret_cast<char*>(data);
        blocks[i].opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
        blocks[i].opaque_count = 1;
        blocks[i].opaque_block = findUserDefinedType(types, "WITHLONG", 0);
    }
    DATA_BLOCK_LIST list = {n, blocks.data()};
    LOGSTRUCTLIST structs{};
    XDR x;
    make_stream(&x, &pipe, XDR_ENCODE);
    REQUIRE(protocol2(&x, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, nullptr, &mallocs, types, &list, V11, &structs, 0, 0) == 0);
    REQUIRE(xdrrec_endofrecord(&x, 1));
    for (int i = 0; i < n; ++i) {
        const size_t begin = pipe.bytes.size();
        REQUIRE(protocol2(&x, UDA_PROTOCOL_STRUCTURES, XDR_SEND, nullptr, &mallocs, types, &blocks[i], V11, &structs, 0, 0) == 0);
        if (is_unsigned[i]) {
            const char as_sent[] = "\0\0\0\013\0\0\0\0\0\0\0\0\0\0\0\001\0\0\0\011long long";    // atomic type, pointer, rank, count, name
            const char name[] = "WITHLONG";    // other definitions have such fields too
            const auto own = std::search(pipe.bytes.begin() + begin, pipe.bytes.end(), name, name + sizeof(name) - 1);
            const auto at = std::search(own, pipe.bytes.end(), as_sent, as_sent + sizeof(as_sent) - 1);
            REQUIRE(at != pipe.bytes.end());
            at[3] = UDA_TYPE_UNSIGNED_LONG64;
        }
    }
    xdr_destroy(&x);
    freeMallocLogList(&mallocs);
    freeUserDefinedTypeList(types);
    free(types);
}

int int_field(int handle, const char* name)
{
    REQUIRE(setIdamDataTree(handle) == 1);
    auto* data = static_cast<int*>(getNodeStructureComponentData(getIdamLogMallocList(handle), getIdamDataTree(handle), name));
    REQUIRE(data != nullptr);
    return *data;
}

} // namespace

// On macOS a structure with an unsigned long long field is refused (structures/untransferredFields.h)
TEST_CASE("batch reply: a structure that is refused is a failure of its own request", "[batch_reply]")
{
    closeUdaError();    // of the tests before this one
    for (int refused = 0; refused < 3; ++refused) {
        CAPTURE(refused);
        std::vector<bool> is_unsigned(3, false);
        is_unsigned[refused] = true;

        Pipe pipe;
        encode_structures(pipe, is_unsigned);
        Decoded d = decode_reply(pipe, 3, true, false);
        REQUIRE(d.rc == 0);
        CHECK(udaNumErrors() == 0);
        for (int i = 0; i < 3; ++i) {
            CAPTURE(i);
            REQUIRE(d.handles[i] >= 0);
#ifdef __APPLE__
            if (i == refused) {
                CHECK(getIdamErrorCode(d.handles[i]) == UDA_STRUCTURE_ERR_REFUSED);
                CHECK(std::string(getIdamErrorMsg(d.handles[i])).find("Structure WITHLONG is refused: its field value") == 0);
                CHECK(getIdamData(d.handles[i]) == nullptr);
                CHECK(getIdamDataNum(d.handles[i]) == 0);
                continue;
            }
#endif
            CHECK(getIdamErrorCode(d.handles[i]) == 0);
            CHECK(int_field(d.handles[i], "before") == 10 + i);
            CHECK(int_field(d.handles[i], "after") == 30 + i);
        }
        release(d);    // int_field() selected one of these handles, and the next reply is read without selecting another

        // A call that does not collect fails as a whole
        Pipe other;
        encode_structures(other, is_unsigned);
        Decoded whole = decode_reply(other, 3, false, false);
#ifdef __APPLE__
        CHECK(whole.rc == UDA_STRUCTURE_ERR_REFUSED);
        for (const int handle : whole.handles) CHECK(handle == -1);
#else
        CHECK(whole.rc == 0);
#endif
        release(whole);
        closeUdaError();
    }
}
