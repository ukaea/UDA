// Structured data received from a peer is checked before it is used: the counts, ranks and sizes it carries are claims by
// the sender. These tests drive the real codecs (xdrUserDefinedData for replies, xdrUserDefinedDataPut for a put) with
// messages a legitimate sender produces, which must be received, and with ones it does not, which must be refused.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/protocolXML2Put.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>
#include <structures/genStructs.h>
#include <structures/struct.h>
#include <structures/xdrUserDefinedData.h>

#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef __APPLE__
#include <malloc/malloc.h>
static size_t usable_size(void* memory) { return malloc_size(memory); }
#else
#include <malloc.h>
static size_t usable_size(void* memory) { return malloc_usable_size(memory); }
#endif

namespace {

using Codec = decltype(&xdrUserDefinedData);
#define EACH_CODEC() const Codec codec = GENERATE(as<Codec>{}, xdrUserDefinedData, xdrUserDefinedDataPut)

// The largest rank of an array whose shape is received (netCDF allows 1024 dimensions)
constexpr int RANK_LIMIT = 1024;
constexpr size_t WIRE_SIZE = 256 * 1024;

struct Wire
{
    std::vector<char> buf;
    XDR xdrs;
    explicit Wire(enum xdr_op op = XDR_ENCODE) : buf(WIRE_SIZE, 0)
    {
        xdrmem_create(&xdrs, buf.data(), static_cast<u_int>(buf.size()), op);
    }
    ~Wire() { xdr_destroy(&xdrs); }
    unsigned size() { return xdr_getpos(&xdrs); }
    void rewind_for_decode()
    {
        xdr_setpos(&xdrs, 0);
        xdrs.x_op = XDR_DECODE;
    }
    void put(int value) { REQUIRE(xdr_int(&xdrs, &value)); }
    void put(float value) { REQUIRE(xdr_float(&xdrs, &value)); }
};

// A structure holding one pointer to floats
struct FloatPointer
{
    float* values;
};

struct FloatPointerType
{
    USERDEFINEDTYPE type;
    FloatPointerType()
    {
        initUserDefinedType(&type);
        std::strcpy(type.name, "FLOATPOINTER");
        COMPOUNDFIELD field;
        initCompoundField(&field);
        std::strcpy(field.name, "values");
        std::strcpy(field.type, "float");
        field.atomictype = UDA_TYPE_FLOAT;
        field.pointer = 1;
        field.count = 1;
        field.size = sizeof(float*);
        addCompoundField(&type, field);
        type.size = sizeof(float*);
    }
    ~FloatPointerType() { free(type.compoundfield); }
};

int run(Codec codec, XDR* xdrs, LOGMALLOCLIST* mallocs, USERDEFINEDTYPE* type, void* holder)
{
    LOGSTRUCTLIST structs;
    USERDEFINEDTYPELIST types;
    initLogStructList(&structs);
    initUserDefinedTypeList(&types);
    NTREE* tree = nullptr;
    return codec(xdrs, mallocs, &structs, &types, type, &holder, 0, 0, nullptr, 0, &tree, 7, UDA_MALLOC_SOURCE_NONE);
}

// What the sender writes for `count` floats of rank `rank` with a shape of `shape_words` words
void write_float_array(Wire& wire, int count, int rank, int shape_words, int values)
{
    wire.put(1);    // there is data
    wire.put(count);
    wire.put(rank);
    for (int i = 0; i < shape_words; ++i) wire.put(1);
    for (int i = 0; i < values; ++i) wire.put(static_cast<float>(i));
}

bool receive_floats(Codec codec, Wire& wire, FloatPointer* out)
{
    FloatPointerType receiver;
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    wire.rewind_for_decode();
    const bool ok = run(codec, &wire.xdrs, &mallocs, &receiver.type, out) != 0;
    freeMallocLogList(&mallocs);    // frees the received arrays
    return ok;
}

} // namespace

TEST_CASE("a pointer array of floats with a shape round trips, and the wire is what the tests below build", "[structured-data]")
{
    EACH_CODEC();
    FloatPointerType sender;
    auto values = static_cast<float*>(malloc(6 * sizeof(float)));    // freed with the log
    for (int i = 0; i < 6; ++i) values[i] = static_cast<float>(i);
    auto shape = static_cast<int*>(malloc(2 * sizeof(int)));
    shape[0] = shape[1] = 1;
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    addMalloc2(&mallocs, values, 6, sizeof(float), "float", 2, shape);
    FloatPointer in = {values};
    Wire sent;
    REQUIRE(run(codec, &sent.xdrs, &mallocs, &sender.type, &in));
    freeMallocLogList(&mallocs);

    Wire built;
    write_float_array(built, 6, 2, 2, 6);
    REQUIRE(sent.size() == built.size());
    CHECK(std::memcmp(sent.buf.data(), built.buf.data(), built.size()) == 0);

    FloatPointer out = {nullptr};
    FloatPointerType receiver;
    LOGMALLOCLIST received;
    initLogMallocList(&received);
    sent.rewind_for_decode();
    REQUIRE(run(codec, &sent.xdrs, &received, &receiver.type, &out));
    REQUIRE(out.values != nullptr);
    CHECK(out.values[5] == 5.0f);
    freeMallocLogList(&received);
}

TEST_CASE("the shape of a received array may have as many dimensions as a format allows and no more", "[structured-data]")
{
    EACH_CODEC();
    for (const int rank : {2, 7, RANK_LIMIT, RANK_LIMIT + 1, 5000}) {
        INFO("rank " << rank);
        Wire wire;
        write_float_array(wire, 6, rank, rank, 6);
        FloatPointer out = {nullptr};
        const bool accepted = receive_floats(codec, wire, &out);
        CHECK(accepted == (rank <= RANK_LIMIT));
    }
}

TEST_CASE("the storage for received atomic data holds what is written, whatever element size the sender gives", "[structured-data]")
{
    // A voided pointer: the type name, count and element size come from the wire
    const int count = 100;
    for (const int stated : {0, 1, 4}) {
        INFO("stated element size " << stated);
        Wire wire;
        for (int i = 0; i < count; ++i) wire.put(static_cast<float>(i));
        wire.rewind_for_decode();
        LOGMALLOCLIST mallocs;
        initLogMallocList(&mallocs);
        char* data = nullptr;
        REQUIRE(xdrAtomicData(&mallocs, &wire.xdrs, "float", count, stated, &data));
        REQUIRE(data != nullptr);
        CHECK(usable_size(data) >= count * sizeof(float));
        CHECK(reinterpret_cast<float*>(data)[count - 1] == static_cast<float>(count - 1));
        freeMallocLogList(&mallocs);
    }
    Wire none;
    char* data = nullptr;
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    none.rewind_for_decode();
    CHECK_FALSE(xdrAtomicData(&mallocs, &none.xdrs, "float", -1, 4, &data));
    freeMallocLogList(&mallocs);
}
