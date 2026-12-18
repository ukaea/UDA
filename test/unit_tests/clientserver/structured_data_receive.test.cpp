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
#include <string>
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

//--------------------------------------------------------------------------------------------------------------------
// Definitions of structure types: the receiver lays data out by them, so each field has to lie within the structure

namespace {

struct Field
{
    const char* name;
    const char* type;
    int atomictype;
    int pointer;
    int rank;
    int count;
    int size;
    int offset;
    int alignment;
};

// Sends the definition of a structure of `size` bytes with the given fields, as a sender holding it would, and receives it
// in a fresh list. Returns whether the receiver accepted it; `received` is the type as received when it did
bool send_definition(const std::vector<Field>& fields, int size, USERDEFINEDTYPE* received, int fieldcount_sent = -1)
{
    USERDEFINEDTYPE type;
    initUserDefinedType(&type);
    std::strcpy(type.name, "DEFINITION");
    type.size = size;
    for (const Field& f : fields) {
        COMPOUNDFIELD field;
        initCompoundField(&field);
        std::strcpy(field.name, f.name);
        std::strcpy(field.type, f.type);
        field.atomictype = f.atomictype;
        field.pointer = f.pointer;
        field.rank = f.rank;
        field.count = f.count;
        field.size = f.size;
        field.offset = f.offset;
        field.alignment = f.alignment;
        if (f.rank > 1) {
            field.shape = static_cast<int*>(calloc(f.rank, sizeof(int)));
        }
        addCompoundField(&type, field);
    }
    if (fieldcount_sent >= 0) type.fieldcount = fieldcount_sent;

    USERDEFINEDTYPELIST list;
    initUserDefinedTypeList(&list);
    Wire wire;
    REQUIRE(xdr_userdefinedtype(&wire.xdrs, &list, &type));
    wire.rewind_for_decode();
    initUserDefinedType(received);
    const bool ok = xdr_userdefinedtype(&wire.xdrs, &list, received) != 0;

    for (int i = 0; i < type.fieldcount && fieldcount_sent < 0; ++i) free(type.compoundfield[i].shape);
    free(type.compoundfield);
    return ok;
}

void release(USERDEFINEDTYPE* received)
{
    for (int i = 0; i < received->fieldcount; ++i) free(received->compoundfield[i].shape);
    free(received->compoundfield);
    free(received->image);
}

constexpr int FLOAT_TYPE = UDA_TYPE_FLOAT;

} // namespace

TEST_CASE("a received structure definition whose fields lie within the structure is accepted", "[structured-data]")
{
    USERDEFINEDTYPE received;
    // struct { int a; double b[4]; } on a 64 bit sender: 4 bytes, 4 of padding, 32 bytes
    REQUIRE(send_definition({{"a", "int", UDA_TYPE_INT, 0, 0, 1, 4, 0, 4}, {"b", "double", UDA_TYPE_DOUBLE, 0, 1, 4, 8, 8, 8}}, 40,
                            &received));
    CHECK(received.fieldcount == 2);
    CHECK(received.size == 40);
    release(&received);

    // The last field fills the structure exactly, and a field with no elements takes no room
    REQUIRE(send_definition({{"a", "int", UDA_TYPE_INT, 0, 0, 1, 4, 0, 4}, {"z", "int", UDA_TYPE_INT, 0, 1, 0, 4, 4, 4}}, 4,
                            &received));
    release(&received);
    REQUIRE(send_definition({}, 0, &received));
    release(&received);
}

TEST_CASE("a definition from a sender with 4 byte pointers is adjusted to the receiver's layout and accepted", "[structured-data]")
{
    USERDEFINEDTYPE received;
    // struct { int a; char* p; } on a 32 bit sender: 8 bytes, the pointer at offset 4
    REQUIRE(send_definition({{"a", "int", UDA_TYPE_INT, 0, 0, 1, 4, 0, 4}, {"p", "char", UDA_TYPE_CHAR, 1, 0, 1, 4, 4, 4}}, 8,
                            &received));
    CHECK(received.compoundfield[1].size == static_cast<int>(sizeof(void*)));
    CHECK(received.compoundfield[1].offset + static_cast<int>(sizeof(void*)) <= received.size);
    release(&received);
}

TEST_CASE("a received structure definition with a field outside the structure is refused", "[structured-data]")
{
    struct Bad
    {
        const char* what;
        std::vector<Field> fields;
        int size;
    };
    const Bad bad[] = {
            {"past the end", {{"a", "int", UDA_TYPE_INT, 0, 0, 1, 4, 0, 4}, {"b", "double", UDA_TYPE_DOUBLE, 0, 1, 5, 8, 8, 8}}, 40},
            {"offset beyond", {{"a", "int", UDA_TYPE_INT, 0, 0, 1, 4, 100, 4}}, 8},
            {"negative offset", {{"a", "int", UDA_TYPE_INT, 0, 0, 1, 4, -4, 4}}, 8},
            {"negative count", {{"a", "int", UDA_TYPE_INT, 0, 1, -1, 4, 0, 4}}, 8},
            {"count that does not fit", {{"a", "int", UDA_TYPE_INT, 0, 1, 1 << 30, 4, 0, 4}, {"b", "int", UDA_TYPE_INT, 0, 0, 1, 4, 4, 4}}, 8},
            {"negative size", {{"a", "int", UDA_TYPE_INT, 0, 0, 1, -4, 0, 4}}, 8},
            {"too many dimensions", {{"a", "int", UDA_TYPE_INT, 0, 5000, 1, 4, 0, 4}}, 8},
            {"negative rank", {{"a", "int", UDA_TYPE_INT, 0, -1, 1, 4, 0, 4}}, 8},
            {"negative structure size", {{"a", "int", UDA_TYPE_INT, 0, 0, 1, 4, 0, 4}}, -8},
    };
    for (const Bad& b : bad) {
        INFO(b.what);
        USERDEFINEDTYPE received;
        CHECK_FALSE(send_definition(b.fields, b.size, &received));
        release(&received);
    }
}

TEST_CASE("a received list of structure definitions with a negative count is refused", "[structured-data]")
{
    USERDEFINEDTYPELIST list;
    initUserDefinedTypeList(&list);
    list.listCount = -3;
    Wire wire;
    REQUIRE(xdr_userdefinedtypelist(&wire.xdrs, &list, true));
    wire.rewind_for_decode();
    USERDEFINEDTYPELIST received;
    initUserDefinedTypeList(&received);
    CHECK_FALSE(xdr_userdefinedtypelist(&wire.xdrs, &received, true));
    CHECK(received.listCount == 0);
}

//--------------------------------------------------------------------------------------------------------------------
// Arrays of strings: entries not received are left empty

namespace {

struct StringPointer
{
    char** strings;
};

struct StringPointerType
{
    USERDEFINEDTYPE type;
    explicit StringPointerType(const char* type_name)
    {
        initUserDefinedType(&type);
        std::strcpy(type.name, "STRINGS");
        COMPOUNDFIELD field;
        initCompoundField(&field);
        std::strcpy(field.name, "strings");
        std::strcpy(field.type, type_name);
        field.atomictype = UDA_TYPE_STRING;
        field.pointer = 1;
        field.count = 1;
        field.size = sizeof(char**);
        addCompoundField(&type, field);
        type.size = sizeof(char**);
    }
    ~StringPointerType() { free(type.compoundfield); }
};

void put_string(Wire& wire, const char* text)
{
    wire.put(static_cast<int>(std::strlen(text)) + 1);
    char* copy = const_cast<char*>(text);
    REQUIRE(xdr_string(&wire.xdrs, &copy, 100));
}

} // namespace

TEST_CASE("entries of an array of strings that were not received are null after a refused decode", "[structured-data]")
{
    EACH_CODEC();
    // "STRING *" is a pointer to pointers (no shape on the wire), "STRING" an array whose shape follows its count
    for (const char* type_name : {"STRING *", "STRING"}) {
        INFO(type_name);
        Wire wire;
        wire.put(1);    // there is data
        wire.put(3);    // three strings
        if (std::strcmp(type_name, "STRING") == 0) wire.put(0);    // rank
        put_string(wire, "hello");
        wire.put(-1);    // the second has a negative length

        // Storage of the size of the array of three pointers, as it was left by an earlier use
        void* dirty = malloc(3 * sizeof(char*));
        std::memset(dirty, 0xAA, 3 * sizeof(char*));
        free(dirty);

        StringPointerType receiver(type_name);
        StringPointer out = {nullptr};
        LOGMALLOCLIST mallocs;
        initLogMallocList(&mallocs);
        wire.rewind_for_decode();
        CHECK_FALSE(run(codec, &wire.xdrs, &mallocs, &receiver.type, &out));
        REQUIRE(out.strings != nullptr);
        CHECK(out.strings[1] == nullptr);
        CHECK(out.strings[2] == nullptr);
        freeMallocLogList(&mallocs);
    }
}

TEST_CASE("an array of strings round trips", "[structured-data]")
{
    EACH_CODEC();
    for (const char* type_name : {"STRING *", "STRING"}) {
        INFO(type_name);
        Wire wire;
        wire.put(1);
        wire.put(3);
        if (std::strcmp(type_name, "STRING") == 0) wire.put(0);
        put_string(wire, "alpha");
        put_string(wire, "");
        put_string(wire, "gamma");

        StringPointerType receiver(type_name);
        StringPointer out = {nullptr};
        LOGMALLOCLIST mallocs;
        initLogMallocList(&mallocs);
        wire.rewind_for_decode();
        REQUIRE(run(codec, &wire.xdrs, &mallocs, &receiver.type, &out));
        REQUIRE(out.strings != nullptr);
        CHECK(std::string(out.strings[0]) == "alpha");
        CHECK(std::string(out.strings[2]) == "gamma");
        freeMallocLogList(&mallocs);
    }
}
