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

TEST_CASE("the storage for received atomic data of every type holds one element of its type, whatever size the sender gives", "[structured-data]")
{
    struct Case { const char* type; size_t element; };
    const Case cases[] = {{"char", 1}, {"short", sizeof(short)}, {"int", sizeof(int)}, {"long long", sizeof(long long)},
                          {"unsigned char", 1}, {"unsigned short", sizeof(short)}, {"unsigned int", sizeof(int)},
#ifndef __APPLE__    // not a type name there
                          {"unsigned long long", sizeof(long long)},
#endif
                          {"float", sizeof(float)}, {"double", sizeof(double)},
                          {"COMPLEX", 2 * sizeof(float)}, {"DCOMPLEX", 2 * sizeof(double)}};
    for (const Case& c : cases) {
        for (const int stated : {0, 1}) {
            INFO(c.type << " stated " << stated);
            Wire wire;
            wire.rewind_for_decode();
            LOGMALLOCLIST mallocs;
            initLogMallocList(&mallocs);
            char* data = nullptr;
            // the wire is empty, so the decode itself fails; the storage is what is checked
            xdrAtomicData(&mallocs, &wire.xdrs, c.type, 10, stated, &data);
            REQUIRE(data != nullptr);
            CHECK(usable_size(data) >= 10 * c.element);
            freeMallocLogList(&mallocs);
        }
    }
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

TEST_CASE("numeric fields of every type are accepted, and refused where the type name does not describe what is received", "[structured-data]")
{
    struct Case { const char* name; int atomic; int size; };
    const Case cases[] = {{"char", UDA_TYPE_CHAR, 1}, {"short", UDA_TYPE_SHORT, 2}, {"int", UDA_TYPE_INT, 4},
                          {"long long", UDA_TYPE_LONG64, 8}, {"unsigned char", UDA_TYPE_UNSIGNED_CHAR, 1},
                          {"unsigned short", UDA_TYPE_UNSIGNED_SHORT, 2}, {"unsigned int", UDA_TYPE_UNSIGNED_INT, 4},
                          {"float", UDA_TYPE_FLOAT, 4}, {"double", UDA_TYPE_DOUBLE, 8},
                          {"COMPLEX", UDA_TYPE_COMPLEX, 8}, {"DCOMPLEX", UDA_TYPE_DCOMPLEX, 16}};
    for (const Case& c : cases) {
        for (const int rank : {0, 1}) {
            INFO(c.name << " rank " << rank);
            const int count = rank == 0 ? 1 : 3;
            USERDEFINEDTYPE received;
            REQUIRE(send_definition({{"v", c.name, c.atomic, 0, rank, count, c.size, 0, c.size > 8 ? 8 : c.size}}, c.size * count, &received));
            release(&received);
            // the same field under a name that is not a type the receiver knows: it describes no storage
            if (c.size * count > 1 && c.atomic != UDA_TYPE_COMPLEX && c.atomic != UDA_TYPE_DCOMPLEX) {    // those are not received into a structure
                REQUIRE_FALSE(send_definition({{"v", "unknown_type", c.atomic, 0, rank, count, 0, 0, 1}}, 1, &received));
                release(&received);
            }
        }
    }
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

//--------------------------------------------------------------------------------------------------------------------
// Fixed arrays of strings (char s[rows][len]) are received in full, so they have to lie within the structure

namespace {

enum class Style {
    Plugin,   // size = count = rows * len, as the in-tree plugins describe such a field
    Unit,     // size of one char, count = rows * len, as a generated definition with a total count describes it
};

struct Layout
{
    USERDEFINEDTYPE type;
    std::vector<int> offsets;    // of the fields, in order
    // `members` is the fields in order: 'S' a char[3][8], 'i' an int, 'c' a char. The structure is laid out as a C
    // compiler on the receiver does
    Layout(const char* members, Style style, int rows = 3, int len = 8)
    {
        initUserDefinedType(&type);
        std::strcpy(type.name, "ROWS");
        int end = 0, max_align = 1, n = 0;
        for (const char* m = members; *m; ++m, ++n) {
            COMPOUNDFIELD field;
            initCompoundField(&field);
            std::string name = "f" + std::to_string(n);
            std::strcpy(field.name, name.c_str());
            if (*m == 'S') {
                std::strcpy(field.type, "STRING");
                field.atomictype = UDA_TYPE_STRING;
                field.rank = 2;
                field.count = rows * len;
                field.shape = static_cast<int*>(malloc(2 * sizeof(int)));
                field.shape[0] = len;
                field.shape[1] = rows;
                field.size = style == Style::Plugin ? field.count : 1;
            } else if (*m == 'i') {
                std::strcpy(field.type, "int");
                field.atomictype = UDA_TYPE_INT;
                field.count = 1;
                field.size = sizeof(int);
            } else {
                std::strcpy(field.type, "char");
                field.atomictype = UDA_TYPE_CHAR;
                field.count = 1;
                field.size = 1;
            }
            field.alignment = getalignmentof(field.type);
            field.offset = newoffset(end, field.type);
            field.offpad = padding(end, field.type);
            end = field.offset + (style == Style::Plugin ? field.size : field.size * field.count);
            if (field.alignment > max_align) max_align = field.alignment;
            offsets.push_back(field.offset);
            addCompoundField(&type, field);
        }
        type.size = end + (max_align - end % max_align) % max_align;
    }
    ~Layout()
    {
        for (int i = 0; i < type.fieldcount; ++i) free(type.compoundfield[i].shape);
        free(type.compoundfield);
    }
};

// Sends the definition and receives it in a fresh list
bool receive_definition(USERDEFINEDTYPE* sent, USERDEFINEDTYPE* received)
{
    USERDEFINEDTYPELIST list;
    initUserDefinedTypeList(&list);
    Wire wire;
    REQUIRE(xdr_userdefinedtype(&wire.xdrs, &list, sent));
    wire.rewind_for_decode();
    initUserDefinedType(received);
    return xdr_userdefinedtype(&wire.xdrs, &list, received) != 0;
}

constexpr size_t CANARY = 32;

} // namespace

TEST_CASE("fixed arrays of strings round trip as the last member, a middle member and before trailing padding", "[structured-data]")
{
    EACH_CODEC();
    const Style style = GENERATE(Style::Plugin, Style::Unit);
    // last: 24 bytes; middle: the int follows it; trailing padding: 24 + 1 char, padded to the alignment of the int
    for (const char* members : {"S", "iS", "Si", "SiS", "ScSi", "iSc"}) {
        INFO(members << (style == Style::Plugin ? " plugin style" : " unit style"));
        Layout sent(members, style);
        USERDEFINEDTYPE received;
        REQUIRE(receive_definition(&sent.type, &received));
        // the receiver arrives at the layout of the sender: same size and offsets
        CHECK(received.size == sent.type.size);
        for (int i = 0; i < received.fieldcount; ++i) CHECK(received.compoundfield[i].offset == sent.offsets[i]);

        // data: every byte of the structure that a field covers has a known value
        std::vector<char> from(sent.type.size + CANARY, 0), to(sent.type.size + CANARY, 0);
        for (int i = 0; i < sent.type.fieldcount; ++i) {
            const COMPOUNDFIELD& f = sent.type.compoundfield[i];
            for (int b = 0; b < f.count; ++b) from[f.offset + b] = static_cast<char>('a' + (i * 7 + b) % 26);
            if (f.rank == 2) {    // each row is a string: it ends within its 8 bytes
                for (int row = 0; row < f.shape[1]; ++row) from[f.offset + row * f.shape[0] + f.shape[0] - 1] = 0;
            }
        }
        std::memset(&to[sent.type.size], 0x5a, CANARY);

        Wire wire;
        LOGMALLOCLIST out_mallocs;
        initLogMallocList(&out_mallocs);
        REQUIRE(run(codec, &wire.xdrs, &out_mallocs, &sent.type, from.data()));
        wire.rewind_for_decode();
        LOGMALLOCLIST in_mallocs;
        initLogMallocList(&in_mallocs);
        REQUIRE(run(codec, &wire.xdrs, &in_mallocs, &received, to.data()));

        for (int i = 0; i < sent.type.fieldcount; ++i) {
            const COMPOUNDFIELD& f = sent.type.compoundfield[i];
            CHECK(std::memcmp(&from[f.offset], &to[f.offset], f.count) == 0);
        }
        for (size_t b = 0; b < CANARY; ++b) CHECK(to[sent.type.size + b] == 0x5a);    // nothing was written past the end
        freeMallocLogList(&in_mallocs);
        freeMallocLogList(&out_mallocs);
        release(&received);
    }
}

TEST_CASE("a fixed array of strings from a sender with 4 byte pointers is received on the receiver's own layout", "[structured-data]")
{
    // struct { char* p; char s[3][8]; } on a 4 byte pointer sender: p at 0 (4 bytes), s at 4, 28 bytes. The receiver
    // recomputes size, offsets and alignment from its own sizes, and the array has to fit that layout
    USERDEFINEDTYPE received;
    Layout sent("S", Style::Unit);
    COMPOUNDFIELD p;
    initCompoundField(&p);
    std::strcpy(p.name, "p");
    std::strcpy(p.type, "char");
    p.atomictype = UDA_TYPE_CHAR;
    p.pointer = 1;
    p.count = 1;
    p.size = 4;
    p.alignment = 4;
    p.offset = 0;
    // rebuild the type with the pointer first
    Layout rebuilt("", Style::Unit);
    addCompoundField(&rebuilt.type, p);
    COMPOUNDFIELD s = sent.type.compoundfield[0];
    s.offset = 4;
    s.offpad = 0;
    s.alignment = 1;
    s.shape = static_cast<int*>(malloc(2 * sizeof(int)));
    s.shape[0] = 8;
    s.shape[1] = 3;
    addCompoundField(&rebuilt.type, s);
    rebuilt.type.size = 28;

    REQUIRE(receive_definition(&rebuilt.type, &received));
    CHECK(received.compoundfield[0].size == static_cast<int>(sizeof(void*)));
    CHECK(received.compoundfield[1].offset == static_cast<int>(sizeof(void*)));    // moved to the receiver's layout
    CHECK(received.size == static_cast<int>(sizeof(void*)) + 24);
    release(&received);
}

TEST_CASE("a received fixed array of strings that runs past the structure is refused", "[structured-data]")
{
    // The shape says 3 strings of 8, the structure ends before they do
    for (int claimed : {23, 16, 8, 1, 0}) {
        INFO(claimed);
        Layout sent("S", Style::Unit);
        sent.type.size = claimed;
        sent.type.compoundfield[0].count = claimed;    // the field's own extent stays within the structure
        USERDEFINEDTYPE received;
        CHECK_FALSE(receive_definition(&sent.type, &received));
        release(&received);
    }
    // A shape whose product does not fit an int
    Layout sent("S", Style::Unit);
    sent.type.compoundfield[0].shape[0] = 1 << 20;
    sent.type.compoundfield[0].shape[1] = 1 << 20;
    USERDEFINEDTYPE received;
    CHECK_FALSE(receive_definition(&sent.type, &received));
    release(&received);
}

TEST_CASE("a definition sized from a summed count cannot hold the array it describes and is refused", "[structured-data]")
{
    // A structure smaller than the array it holds is refused, however its count was arrived at
    Layout sent("S", Style::Unit);
    sent.type.compoundfield[0].count = 3 + 8;
    sent.type.size = 11;
    USERDEFINEDTYPE received;
    CHECK_FALSE(receive_definition(&sent.type, &received));
    release(&received);
}

//--------------------------------------------------------------------------------------------------------------------
// Strings held in a structure, and structures held in a structure, lie within it

TEST_CASE("single strings and arrays of strings held in a structure are accepted when they fit and refused when they do not", "[structured-data]")
{
    struct Case { const char* type; int atomic; int rank; int count; int size; int bytes; bool fits; };
    const Case cases[] = {
        {"STRING", UDA_TYPE_STRING, 1, 8, 1, 8, true},
        {"STRING", UDA_TYPE_STRING, 1, 8, 1, 7, false},
        {"STRING", UDA_TYPE_STRING2, 1, 8, 1, 8, true},
        {"STRING2", UDA_TYPE_STRING2, 1, 8, 1, 7, false},
        {"STRING *", UDA_TYPE_STRING, 1, 3, 8, 3 * static_cast<int>(sizeof(char*)), true},
        // a type name the receiver does not know describes no storage
        {"void", UDA_TYPE_VOID, 0, 1, 0, 1, false},
        {"unknown_type", UDA_TYPE_STRING, 1, 1024, 0, 1, false},
        {"unknown_type", UDA_TYPE_STRING2, 1, 1024, 0, 1, false},
    };
    for (const Case& c : cases) {
        INFO(c.type << " atomic " << c.atomic << " count " << c.count << " structure " << c.bytes << " fits " << c.fits);
        USERDEFINEDTYPE received;
        const bool accepted = send_definition({{"s", c.type, c.atomic, 0, c.rank, c.count, c.size, 0, 1}}, c.bytes, &received);
        CHECK(accepted == c.fits);
        release(&received);
    }
}

TEST_CASE("a structure held within a structure that was defined after it is refused rather than written past its holder", "[structured-data]")
{
    EACH_CODEC();
    // TOP { MID m; }  MID { int a; INNER in; }  INNER { double x[8]; }: a list that names MID before INNER
    auto field = [](const char* name, const char* type, int atomic, int count, int rank, int size, int offset) {
        COMPOUNDFIELD f;
        initCompoundField(&f);
        std::strcpy(f.name, name);
        std::strcpy(f.type, type);
        f.atomictype = atomic;
        f.count = count;
        f.rank = rank;
        f.size = size;
        f.offset = offset;
        f.alignment = getalignmentof(type);
        if (rank == 1) {
            f.shape = static_cast<int*>(malloc(sizeof(int)));
            f.shape[0] = count;
        }
        return f;
    };
    USERDEFINEDTYPELIST sent;
    initUserDefinedTypeList(&sent);
    USERDEFINEDTYPE inner, mid, top;
    initUserDefinedType(&inner);
    std::strcpy(inner.name, "INNER");
    inner.size = 64;
    addCompoundField(&inner, field("x", "double", UDA_TYPE_DOUBLE, 8, 1, 8, 0));
    initUserDefinedType(&mid);
    std::strcpy(mid.name, "MID");
    mid.size = 72;
    addCompoundField(&mid, field("a", "int", UDA_TYPE_INT, 1, 0, 4, 0));
    addCompoundField(&mid, field("in", "INNER", UDA_TYPE_UNKNOWN, 1, 0, 64, 8));
    initUserDefinedType(&top);
    std::strcpy(top.name, "TOP");
    top.size = 72;
    addCompoundField(&top, field("m", "MID", UDA_TYPE_UNKNOWN, 1, 0, 72, 0));
    addUserDefinedType(&sent, mid);
    addUserDefinedType(&sent, inner);
    addUserDefinedType(&sent, top);

    std::vector<char> data(72, 0);
    Wire wire;
    REQUIRE(xdr_userdefinedtypelist(&wire.xdrs, &sent, true));
    {
        LOGMALLOCLIST mallocs;
        initLogMallocList(&mallocs);
        LOGSTRUCTLIST structs;
        initLogStructList(&structs);
        NTREE* tree = nullptr;
        void* holder = data.data();
        codec(&wire.xdrs, &mallocs, &structs, &sent, findUserDefinedType(&sent, "TOP", 0), &holder, 0, 0, nullptr, 0, &tree, 7,
              UDA_MALLOC_SOURCE_NONE);
        freeMallocLogList(&mallocs);
    }
    freeUserDefinedTypeList(&sent);
    wire.rewind_for_decode();
    USERDEFINEDTYPELIST received;
    initUserDefinedTypeList(&received);
    REQUIRE(xdr_userdefinedtypelist(&wire.xdrs, &received, true));

    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    NTREE* tree = nullptr;
    void* holder = nullptr;
    CHECK_FALSE(codec(&wire.xdrs, &mallocs, &structs, &received, findUserDefinedType(&received, "TOP", 0), &holder, 1, 0,
                      nullptr, 0, &tree, 7, UDA_MALLOC_SOURCE_NONE));
    freeMallocLogList(&mallocs);
    freeUserDefinedTypeList(&received);
}

TEST_CASE("a non-pointer void field is refused when a pointer does not fit, whatever its atomic type", "[structured-data]")
{
    for (const int atomic : {UDA_TYPE_UNSIGNED_CHAR, UDA_TYPE_CHAR, UDA_TYPE_VOID, UDA_TYPE_UNKNOWN, UDA_TYPE_DOUBLE}) {
        INFO("atomic type " << atomic);
        USERDEFINEDTYPE received;
        CHECK_FALSE(send_definition({{"pad", "double", UDA_TYPE_DOUBLE, 0, 0, 1, 8, 0, 8}, {"v", "void", atomic, 0, 0, 1, 1, 8, 1}}, 9,
                                    &received));
        release(&received);
    }
}

//--------------------------------------------------------------------------------------------------------------------
// Every combination of atomic type, type name, pointer and rank at the end of a small structure: nothing is written past
// the structure the receiver lays out, or the definition or data is refused

namespace {

struct Cell
{
    int atomic;
    const char* name;
    int pointer;
    int rank;
    bool own_size;    // the sender gives the size the receiver derives from the type name, so its layout is kept
};

// One field at the last byte of a structure of 9 bytes, following an 8 byte member, as a sender describes it; the sender's
// data are bytes that form short strings. Returns 0 when not encodable, 1 when refused, 2 when decoded, -1 when the
// receiver wrote past its structure
int matrix_cell(Codec codec, const Cell& cell)
{
    const bool put = codec == xdrUserDefinedDataPut;
    auto make_field = [&](const char* name, const char* type, int atomic, int pointer, int rank, int count, int size, int offset) {
        COMPOUNDFIELD f;
        initCompoundField(&f);
        std::strcpy(f.name, name);
        std::strcpy(f.type, type);
        f.atomictype = atomic;
        f.pointer = pointer;
        f.rank = rank;
        f.count = count;
        f.size = size;
        f.offset = offset;
        f.alignment = getalignmentof(type);
        if (rank == 1) {
            f.shape = static_cast<int*>(malloc(sizeof(int)));
            f.shape[0] = count;
        } else if (rank > 1) {
            f.shape = static_cast<int*>(malloc(rank * sizeof(int)));
            f.shape[0] = 4;
            f.shape[1] = count / 4;
        }
        return f;
    };
    const int count = cell.rank == 0 ? 1 : 8;

    USERDEFINEDTYPELIST sent;
    initUserDefinedTypeList(&sent);
    USERDEFINEDTYPE known;
    initUserDefinedType(&known);
    std::strcpy(known.name, "KNOWN");
    known.size = 64;
    addCompoundField(&known, make_field("k", "double", UDA_TYPE_DOUBLE, 0, 1, 8, 8, 0));
    USERDEFINEDTYPE top;
    initUserDefinedType(&top);
    std::strcpy(top.name, "T");
    top.size = 9;
    addCompoundField(&top, make_field("pad", "double", UDA_TYPE_DOUBLE, 0, 0, 1, 8, 0));
    addUserDefinedType(&sent, known);
    const int own = cell.pointer ? static_cast<int>(sizeof(void*)) : static_cast<int>(getsizeof(&sent, cell.name));
    addCompoundField(&top, make_field("v", cell.name, cell.atomic, cell.pointer, cell.rank, count,
                                      cell.own_size ? own : (cell.pointer ? 8 : 1), 8));
    addUserDefinedType(&sent, top);

    int result = 0;
    std::vector<char> data(4096);
    for (size_t i = 0; i < data.size(); ++i) data[i] = (i % 7 == 6) ? 0 : static_cast<char>('a' + i % 20);
    // a pointer field of the sender points nowhere, so only its slot is exchanged

    LOGMALLOCLIST out_mallocs;
    initLogMallocList(&out_mallocs);
    Wire wire;
    bool encoded = xdr_userdefinedtypelist(&wire.xdrs, &sent, true) != 0;    // the stream is encoded as the reply stream is
    if (encoded) {
        for (int i = 0; i < 16; ++i) {    // the pointer slot of the sender is null
            if (cell.pointer) std::memset(&data[8], 0, 8);
        }
        LOGSTRUCTLIST structs;
        initLogStructList(&structs);
        NTREE* tree = nullptr;
        void* holder = data.data();
        encoded = xdrUserDefinedData(&wire.xdrs, &out_mallocs, &structs, &sent, findUserDefinedType(&sent, "T", 0), &holder, 0, 0, nullptr, 0,
                        &tree, 7, UDA_MALLOC_SOURCE_NONE) != 0;
    }
    if (encoded) {
        wire.rewind_for_decode();
        USERDEFINEDTYPELIST received;
        initUserDefinedTypeList(&received);
        const bool list_ok = (put ? xdr_userdefinedtypelistPut(&wire.xdrs, &received) : xdr_userdefinedtypelist(&wire.xdrs, &received, true)) != 0;
        result = 1;
        USERDEFINEDTYPE* t = list_ok ? findUserDefinedType(&received, "T", 0) : nullptr;
        if (t != nullptr) {
            constexpr size_t GUARD = 512;
            std::vector<char> storage(t->size + GUARD, 0x5a);
            LOGMALLOCLIST mallocs;
            initLogMallocList(&mallocs);
            LOGSTRUCTLIST structs;
            initLogStructList(&structs);
            NTREE* tree = nullptr;
            void* holder = storage.data();
            if (codec(&wire.xdrs, &mallocs, &structs, &received, t, &holder, 0, 0, nullptr, 0, &tree, 7, UDA_MALLOC_SOURCE_NONE)) {
                result = 2;
            }
            for (size_t b = 0; b < GUARD; ++b) {
                if (storage[t->size + b] != 0x5a) {
                    result = -1;
                    break;
                }
            }
            freeMallocLogList(&mallocs);
        }
        freeUserDefinedTypeList(&received);
    }
    freeMallocLogList(&out_mallocs);
    freeUserDefinedTypeList(&sent);
    return result;
}

} // namespace

TEST_CASE("nothing is written past a received structure for any atomic type, type name, pointer and rank", "[structured-data]")
{
    std::vector<int> atomics;
    for (int a = -1; a <= 24; ++a) atomics.push_back(a);
    atomics.push_back(UDA_TYPE_STRING2);
    atomics.push_back(100);
    const char* names[] = {"int", "unknown_type", "void", "STRING", "STRING *", "KNOWN", "double", "unsigned char", "char"};
    int cells = 0, not_encodable = 0, refused = 0, decoded = 0;
    for (const Codec codec : {&xdrUserDefinedData, &xdrUserDefinedDataPut}) {
        for (const int atomic : atomics) {
            for (const char* name : names) {
                for (const int pointer : {0, 1}) {
                    for (const int rank : {0, 1, 2}) {
                      for (const bool own_size : {false, true}) {
                        const Cell cell{atomic, name, pointer, rank, own_size};
                        INFO((codec == xdrUserDefinedData ? "reply" : "put") << " atomic " << atomic << " name " << name << " pointer "
                                                                             << pointer << " rank " << rank << " own size " << own_size);
                        const int result = matrix_cell(codec, cell);
                        CHECK(result >= 0);
                        ++cells;
                        if (result == 0) ++not_encodable;
                        if (result == 1) ++refused;
                        if (result == 2) ++decoded;
                      }
                    }
                }
            }
        }
    }
    WARN("cells " << cells << ": not encodable " << not_encodable << ", refused " << refused << ", decoded " << decoded
                  << ", wrote past the structure " << cells - not_encodable - refused - decoded);
}

TEST_CASE("a void field with the atomic type of a byte is not received over the structure that holds it", "[structured-data]")
{
    for (const Codec codec : {&xdrUserDefinedData, &xdrUserDefinedDataPut}) {
        const int result = matrix_cell(codec, Cell{UDA_TYPE_UNSIGNED_CHAR, "void", 0, 0, true});
        CHECK(result >= 0);
    }
}
