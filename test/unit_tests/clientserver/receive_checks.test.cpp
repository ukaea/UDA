// The counts, sizes and text received from a peer are checked before they are used to allocate, index or read. Each
// message is written by the real encoders and has to be received as it is; with a value that no peer sends it has to be
// refused, and what was received so far has to be left in a state that can be freed.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/protocolXML2Put.h>
#include <clientserver/readXDRFile.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>
#include <structures/accessors.h>
#include <structures/genStructs.h>
#include <structures/parseIncludeFile.h>
#include <structures/struct.h>
#include <structures/xdrUserDefinedData.h>

#include <unistd.h>

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#ifdef __APPLE__
#include <malloc/malloc.h>
[[maybe_unused]] static size_t usable_size(const void* memory) { return malloc_size(memory); }
#else
#include <malloc.h>
[[maybe_unused]] static size_t usable_size(const void* memory) { return malloc_usable_size(const_cast<void*>(memory)); }
#endif

namespace {

constexpr int V11 = 11;

// An XDR record stream, as the client and server use, over bytes in memory
class Stream
{
  public:
    XDR xdrs;

    Stream() { create(XDR_ENCODE); }
    explicit Stream(std::vector<char> message) : bytes(std::move(message))
    {
        create(XDR_DECODE);
        REQUIRE(xdrrec_skiprecord(&xdrs));
    }
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;
    ~Stream() { xdr_destroy(&xdrs); }

    // The record written so far, with 4 byte words of it replaced (the first word is the length of the record)
    std::vector<char> message(const std::vector<std::pair<size_t, int>>& changes = {})
    {
        REQUIRE(xdrrec_endofrecord(&xdrs, 1));
        auto changed = bytes;
        for (const auto& [word, value] : changes) {
            for (int i = 0; i < 4; ++i) {
                changed.at(4 * (word + 1) + i) = static_cast<char>(static_cast<unsigned>(value) >> (24 - 8 * i));
            }
        }
        return changed;
    }

  private:
    std::vector<char> bytes;
    size_t position = 0;

    void create(enum xdr_op op)
    {
#if defined(__APPLE__) || defined(__TIRPC__)
        using Callback = int (*)(void*, void*, int);
#else
        using Callback = int (*)(char*, char*, int);
#endif
        xdrrec_create(&xdrs, 4096, 4096, reinterpret_cast<char*>(this), reinterpret_cast<Callback>(read),
                      reinterpret_cast<Callback>(write));
        xdrs.x_op = op;
    }
    static int read(void* handle, void* buffer, int size)
    {
        auto self = static_cast<Stream*>(handle);
        const size_t left = self->bytes.size() - self->position;
        const size_t n = left < static_cast<size_t>(size) ? left : static_cast<size_t>(size);
        if (n == 0) return -1;
        std::memcpy(buffer, self->bytes.data() + self->position, n);
        self->position += n;
        return static_cast<int>(n);
    }
    static int write(void* handle, void* buffer, int size)
    {
        auto self = static_cast<Stream*>(handle);
        auto from = static_cast<const char*>(buffer);
        self->bytes.insert(self->bytes.end(), from, from + size);
        return size;
    }
};

int run(Stream& stream, int protocol_id, int direction, void* what, LOGMALLOCLIST* mallocs = nullptr,
        USERDEFINEDTYPELIST* types = nullptr, unsigned int flags = 0)
{
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    return protocol2(&stream.xdrs, protocol_id, direction, nullptr, mallocs, types, what, V11, &structs, flags,
                     UDA_MALLOC_SOURCE_NONE);
}

} // namespace

TEST_CASE("a request block is received, and refused with a count it does not hold", "[receive-checks]")
{
    const int count = GENERATE(1, 3000);    // a large batch: there is no limit
    std::vector<REQUEST_DATA> requests(count);
    for (auto& request : requests) {
        initRequestData(&request);
        std::strcpy(request.signal, "a signal");
    }
    REQUEST_BLOCK sent = {count, requests.data()};
    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_REQUEST_BLOCK, XDR_SEND, &sent) == 0);
    REQUEST_BLOCK received;
    initRequestBlock(&received);

    SECTION("as sent")
    {
        Stream in(out.message());
        REQUIRE(run(in, UDA_PROTOCOL_REQUEST_BLOCK, XDR_RECEIVE, &received) == 0);
        REQUIRE(received.num_requests == count);
        CHECK(std::strcmp(received.requests[count - 1].signal, "a signal") == 0);
    }
    SECTION("with another count")
    {
        Stream in(out.message({{0, GENERATE(-1, INT_MIN, INT_MAX)}}));
        CHECK(run(in, UDA_PROTOCOL_REQUEST_BLOCK, XDR_RECEIVE, &received) != 0);
        // Those that were initialised, and so can be freed
        REQUIRE(received.num_requests >= 0);
        REQUIRE(received.num_requests <= count + 1);
    }
    freeRequestBlock(&received);
}

TEST_CASE("a list of data blocks is received, and refused with a count it does not hold", "[receive-checks]")
{
    float values[3] = {1, 2, 3};
    std::vector<DATA_BLOCK> blocks(2);
    for (auto& block : blocks) {
        initDataBlock(&block);
        block.data_type = UDA_TYPE_FLOAT;
        block.data_n = 3;
        block.data = reinterpret_cast<char*>(values);
    }
    DATA_BLOCK_LIST sent = {2, blocks.data()};
    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, &sent) == 0);
    DATA_BLOCK_LIST received;
    initDataBlockList(&received);

    SECTION("as sent")
    {
        Stream in(out.message());
        REQUIRE(run(in, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_RECEIVE, &received) == 0);
        REQUIRE(received.count == 2);
        CHECK(reinterpret_cast<float*>(received.data[1].data)[2] == 3);
    }
    SECTION("with another count")
    {
        Stream in(out.message({{0, GENERATE(-1, 100000)}}));
        CHECK(run(in, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_RECEIVE, &received) != 0);
        REQUIRE(received.count >= 0);
        REQUIRE(received.count <= 3);
    }
    freeDataBlockList(&received);
}

TEST_CASE("put data is received with room for its name", "[receive-checks]")
{
    // Lengths for which the allocation of one more than the length is exactly full, on macOS and with glibc
    const unsigned int length = GENERATE(15u, 23u, 39u);
    float values[2] = {1, 2};
    const std::string name(length, 'n');
    PUTDATA_BLOCK block;
    initIdamPutDataBlock(&block);
    block.data_type = UDA_TYPE_FLOAT;
    block.count = 2;
    block.data = reinterpret_cast<const char*>(values);
    block.blockName = name.c_str();
    block.blockNameLength = length;
    PUTDATA_BLOCK_LIST sent = {1, 1, &block};
    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_PUTDATA_BLOCK_LIST, XDR_SEND, &sent) == 0);

    Stream in(out.message());
    PUTDATA_BLOCK_LIST received;
    initPutDataBlockList(&received);
    REQUIRE(run(in, UDA_PROTOCOL_PUTDATA_BLOCK_LIST, XDR_RECEIVE, &received) == 0);
    REQUIRE(received.blockCount == 1);
    PUTDATA_BLOCK& got = received.putDataBlock[0];
    CHECK(got.blockName == name);
    CHECK(reinterpret_cast<const float*>(got.data)[1] == 2);
    CHECK(usable_size(got.blockName) >= length + 2);
    free(const_cast<char*>(got.blockName));
    free(const_cast<char*>(got.data));
    freePutDataBlockList(&received);
}

//--------------------------------------------------------------------------------------------------------------------
// Structured data

namespace {

struct Point
{
    int x;
    char* text;
};

struct Holder
{
    Point* points;
};

COMPOUNDFIELD make_field(const char* name, const char* type, int atomictype, int pointer, size_t size, size_t offset)
{
    COMPOUNDFIELD field;
    initCompoundField(&field);
    std::strcpy(field.name, name);
    std::strcpy(field.type, type);
    field.atomictype = atomictype;
    field.pointer = pointer;
    field.count = 1;
    field.size = static_cast<int>(size);
    field.offset = static_cast<int>(offset);
    field.alignment = static_cast<int>(size);
    return field;
}

USERDEFINEDTYPE make_type(const char* name, size_t size, const std::vector<COMPOUNDFIELD>& fields)
{
    USERDEFINEDTYPE type;
    initUserDefinedType(&type);
    std::strcpy(type.name, name);
    type.size = static_cast<int>(size);
    type.idamclass = UDA_TYPE_COMPOUND;
    for (const auto& field : fields) addCompoundField(&type, field);
    return type;
}

USERDEFINEDTYPE point_type()
{
    return make_type("POINT", sizeof(Point),
                     {make_field("x", "int", UDA_TYPE_INT, 0, sizeof(int), offsetof(Point, x)),
                      make_field("text", "STRING", UDA_TYPE_STRING, 1, sizeof(char*), offsetof(Point, text))});
}

} // namespace

namespace {

// A field laid out as the receiver expects, so that it keeps the offset it was sent with
COMPOUNDFIELD place_field(const char* name, const char* type, int atomictype, int pointer, size_t size, size_t offset)
{
    COMPOUNDFIELD field = make_field(name, type, atomictype, pointer, size, offset);
    field.alignment = getalignmentof(type);
    return field;
}

// Whether a list of these definitions, sent as part of a file or a record, is received
bool definitions_received(const std::vector<USERDEFINEDTYPE>& definitions)
{
    USERDEFINEDTYPELIST sent, received;
    initUserDefinedTypeList(&sent);
    initUserDefinedTypeList(&received);
    for (const auto& definition : definitions) addUserDefinedType(&sent, definition);
    std::vector<char> buffer(256 * 1024);
    XDR wire;
    xdrmem_create(&wire, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
    REQUIRE(xdr_userdefinedtypelist(&wire, &sent, true));
    xdr_setpos(&wire, 0);
    wire.x_op = XDR_DECODE;
    const bool rc = xdr_userdefinedtypelist(&wire, &received, true) != 0;
    if (rc) {
        REQUIRE(received.listCount == sent.listCount);
        for (int i = 0; i < sent.listCount; ++i) {
            for (int j = 0; j < sent.userdefinedtype[i].fieldcount; ++j) {
                CHECK(received.userdefinedtype[i].compoundfield[j].offset ==
                      sent.userdefinedtype[i].compoundfield[j].offset);
            }
        }
    }
    xdr_destroy(&wire);
    freeUserDefinedTypeList(&sent);
    freeUserDefinedTypeList(&received);
    return rc;
}

} // namespace

TEST_CASE("a definition whose fields each have their own place is received", "[receive-checks]")
{
    const auto int_at = [](const char* name, size_t offset) {
        return place_field(name, "int", UDA_TYPE_INT, 0, sizeof(int), offset);
    };
    COMPOUNDFIELD array = int_at("array", 0);
    array.rank = 1;
    array.count = 3;
    array.shape = static_cast<int*>(calloc(1, sizeof(int)));
    array.shape[0] = 3;
    COMPOUNDFIELD none = place_field("none", "char", UDA_TYPE_CHAR, 0, 1, 4);
    none.count = 0;
    none.rank = 1;
    COMPOUNDFIELD unset;
    initCompoundField(&unset);
    unset.alignment = getalignmentof(unset.type);

    CHECK(definitions_received({make_type("NEXT", 8, {int_at("a", 0), int_at("b", 4)})}));
    CHECK(definitions_received({make_type("ANY_ORDER", 12, {int_at("a", 8), int_at("b", 0), int_at("c", 4)})}));
    CHECK(definitions_received({make_type("UNPADDED", 9, {place_field("a", "char", UDA_TYPE_CHAR, 0, 1, 0),
                                                          place_field("b", "double", UDA_TYPE_DOUBLE, 0, 8, 1)})}));
    CHECK(definitions_received({make_type("ARRAY", 16, {array, int_at("b", 12)})}));
    CHECK(definitions_received({make_type("EMPTY_FIELDS", 8, {int_at("a", 0), none, unset, int_at("b", 4)})}));
    CHECK(definitions_received({make_type("HELD", 8, {int_at("a", 0), int_at("b", 4)}),
                                make_type("HOLDS", 12, {place_field("held", "HELD", UDA_TYPE_UNKNOWN, 0, 8, 0),
                                                        int_at("after", 8)})}));

    // Those that every peer has
    USERDEFINEDTYPELIST* initial = nullptr;
    getInitialUserDefinedTypeList(&initial);
    std::vector<USERDEFINEDTYPE> copies;
    for (int i = 0; i < initial->listCount; ++i) {
        copies.emplace_back();
        copyUserDefinedType(&initial->userdefinedtype[i], &copies.back());
    }
    CHECK(definitions_received(copies));
    freeUserDefinedTypeList(initial);
    free(initial);
}

TEST_CASE("a definition whose fields share a place is refused", "[receive-checks]")
{
    const auto int_at = [](const char* name, size_t offset) {
        return place_field(name, "int", UDA_TYPE_INT, 0, sizeof(int), offset);
    };
    CHECK_FALSE(definitions_received({make_type("SAME", 8, {int_at("a", 0), int_at("b", 0)})}));
    CHECK_FALSE(definitions_received({make_type("PART", 8, {int_at("a", 2), int_at("b", 0)})}));
    CHECK_FALSE(definitions_received({make_type(
        "POINTERS", sizeof(char*), {place_field("a", "STRING *", UDA_TYPE_STRING, 1, sizeof(char*), 0),
                                    place_field("b", "char *", UDA_TYPE_CHAR, 1, sizeof(char*), 0)})}));
    CHECK_FALSE(definitions_received({make_type("BY_ATOMIC_TYPE", 16, {place_field("a", "int", UDA_TYPE_DOUBLE, 0, 4, 0),
                                                                       int_at("b", 4)})}));
    CHECK_FALSE(definitions_received({make_type("HELD", 8, {int_at("a", 0), int_at("b", 4)}),
                                      make_type("HOLDS", 12, {place_field("held", "HELD", UDA_TYPE_UNKNOWN, 0, 8, 0),
                                                              int_at("after", 4)})}));
}

TEST_CASE("a structure is received within another only when it was defined first", "[receive-checks]")
{
    const auto codec = GENERATE(as<decltype(&xdrUserDefinedData)>{}, xdrUserDefinedData, xdrUserDefinedDataPut);
    const bool held_first = GENERATE(true, false);
    const auto int_at = [](const char* name, size_t offset) {
        return place_field(name, "int", UDA_TYPE_INT, 0, sizeof(int), offset);
    };
    const auto held = make_type("HELD", 8, {int_at("a", 0), int_at("b", 4)});
    COMPOUNDFIELD after = int_at("after", 8);
    after.rank = 1;
    after.count = 3;
    after.shape = static_cast<int*>(calloc(1, sizeof(int)));
    // Defined first, the size of the structure held is not known, and so the member after it is given the same place
    const auto holds = make_type("HOLDS", 20, {place_field("held", "HELD", UDA_TYPE_UNKNOWN, 0, 8, 0), after});
    USERDEFINEDTYPELIST sent, types;
    initUserDefinedTypeList(&sent);
    initUserDefinedTypeList(&types);
    addUserDefinedType(&sent, held_first ? held : holds);
    addUserDefinedType(&sent, held_first ? holds : held);
    std::vector<char> buffer(64 * 1024);
    XDR wire;
    xdrmem_create(&wire, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
    REQUIRE(xdr_userdefinedtypelist(&wire, &sent, true));
    for (int value : {1, 1, 11, 22, 33, 44, 55}) REQUIRE(xdr_int(&wire, &value));    // both have data, then the members
    xdr_setpos(&wire, 0);
    wire.x_op = XDR_DECODE;
    REQUIRE(xdr_userdefinedtypelist(&wire, &types, true));

    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    int members[16] = {};    // larger than the structure
    void* data = members;
    NTREE* tree = nullptr;
    const int rc = codec(&wire, &mallocs, &structs, &types, findUserDefinedType(&types, "HOLDS", 0), &data, 0, 0, nullptr,
                         0, &tree, 7, UDA_MALLOC_SOURCE_NONE);
    CHECK((rc != 0) == held_first);
    if (held_first) {
        CHECK(members[0] == 11);
        CHECK(members[1] == 22);
        CHECK(members[4] == 55);
    }
    xdr_destroy(&wire);
    freeMallocLogList(&mallocs);
    freeUserDefinedTypeList(&sent);
    freeUserDefinedTypeList(&types);
}

namespace {

// Shapes of an array with a count of 6, and whether they are received
struct Shape
{
    std::vector<int> extents;
    bool received;
};

const std::vector<Shape>& shapes_of_six()
{
    static const std::vector<Shape> shapes = {
        {{2, 3}, true},         {{2, 2}, true},          {{1, 1, 6}, true},
        {{100, 0}, true},       {{0, 100, 100}, true},   {{2, 4}, false},
        {{100, 100}, false},    {{-1, -6}, false},       {{-2, 3}, false},
        {{0, -1}, false},       {{100, -1}, false},      {{100, 100, -1}, false},
        {{65536, 65536}, false}, {{INT_MAX, INT_MAX, INT_MAX, 4}, false}};
    return shapes;
}

} // namespace

TEST_CASE("the name of a member's type agrees with its atomic type", "[receive-checks]")
{
    struct Named
    {
        int atomictype;
        const char* type;
        bool by_value;    // whether it is received as a member held by value, and as a pointer
        bool by_pointer;
    };
    const Named names[] = {
        // As sent: by defineField() and addStructureField(), by plugins that name a type with udaNameType(), and by
        // parseIncludeFile(), which gives an enumeration as an unsigned int
        {UDA_TYPE_CHAR, "char", true, true},
        {UDA_TYPE_CHAR, "char *", true, true},
        {UDA_TYPE_UNSIGNED_CHAR, "unsigned char", true, true},
        {UDA_TYPE_SHORT, "short", true, true},
        {UDA_TYPE_UNSIGNED_SHORT, "unsigned short *", true, true},
        {UDA_TYPE_INT, "int", true, true},
        {UDA_TYPE_UNSIGNED_INT, "unsigned int", true, true},
        {UDA_TYPE_LONG, "int", true, true},
        {UDA_TYPE_LONG, "long", true, true},
        {UDA_TYPE_UNSIGNED_LONG, "unsigned int *", true, true},
        {UDA_TYPE_LONG64, "long long", true, true},
        {UDA_TYPE_LONG64, "long long *", true, true},
        {UDA_TYPE_UNSIGNED_LONG64, "unsigned long long", true, true},
        {UDA_TYPE_FLOAT, "float *", true, true},
        {UDA_TYPE_DOUBLE, "double", true, true},
        {UDA_TYPE_COMPLEX, "unknown", true, true},
        {UDA_TYPE_VOID, "void", true, true},
        {UDA_TYPE_VOID, "void *", true, true},
        {UDA_TYPE_STRING, "STRING", true, true},
        {UDA_TYPE_STRING, "STRING *", true, true},
        {UDA_TYPE_STRING, "char", true, true},
        {UDA_TYPE_STRING, "char *", true, true},
        {UDA_TYPE_UNKNOWN, "OTHER", true, true},
        // Not sent, and read as no more than is received
        {UDA_TYPE_CHAR, "STRING", false, true},
        {UDA_TYPE_DOUBLE, "float", true, true},
        {UDA_TYPE_INT, "OTHER", true, true},
        // More would be read than is received, or pointers that were not
        {UDA_TYPE_FLOAT, "double", false, false},
        {UDA_TYPE_CHAR, "int *", false, false},
        {UDA_TYPE_SHORT, "unsigned long long", false, false},
        {UDA_TYPE_STRING, "double", false, false},
        {UDA_TYPE_LONG64, "STRING *", false, false},
        {UDA_TYPE_CHAR, "STRING *", false, false},
        {UDA_TYPE_STRING2, "STRING *", false, false},
        {UDA_TYPE_INT, "STRING", false, false},
        {UDA_TYPE_STRING, "STRINGS", false, false},
    };
    for (const auto& named : names) {
        CAPTURE(named.atomictype, named.type);
        const auto received = [&named](int pointer) {
            USERDEFINEDTYPELIST none = {};
            const size_t size = pointer ? sizeof(void*) : getsizeof(&none, named.type);
            return definitions_received({make_type("OTHER", 4, {place_field("x", "int", UDA_TYPE_INT, 0, 4, 0)}),
                                         make_type("NAMED", 16, {place_field("a", named.type, named.atomictype, pointer, size, 0)})});
        };
        CHECK(received(0) == named.by_value);
        CHECK(received(1) == named.by_pointer);
    }
}

TEST_CASE("every type of member that defineField gives is received", "[receive-checks]")
{
    for (const unsigned short type : {SCALARDOUBLE, ARRAYDOUBLE, SCALARFLOAT, ARRAYFLOAT, SCALARLONG64, ARRAYLONG64,
                                      SCALARULONG64, ARRAYULONG64, SCALARINT, ARRAYINT, SCALARUINT, ARRAYUINT, SCALARSHORT,
                                      ARRAYSHORT, SCALARUSHORT, ARRAYUSHORT, SCALARCHAR, ARRAYCHAR, SCALARSTRING,
                                      ARRAYSTRING, ARRAYVOID, SCALARUCHAR, ARRAYUCHAR}) {
        CAPTURE(type);
        COMPOUNDFIELD field;
        int offset = 0;
        defineField(&field, "a", "", &offset, type);
        REQUIRE(field.type[0] != '\0');
        CHECK(definitions_received({make_type("DEFINED", offset, {field})}));
    }
}

TEST_CASE("a pointer member without data is not cast", "[receive-checks]")
{
    // A null pointer, and a member of a type that was not declared, for which nothing is received
    const auto [name, atomictype] =
        GENERATE(table<const char*, int>({{"double", UDA_TYPE_DOUBLE}, {"COLOUR", UDA_TYPE_ENUM}, {"COLOUR", UDA_TYPE_COMPOUND}}));
    CHECK(definitions_received({make_type("PALETTE", 8, {place_field("a", name, atomictype, 1, 8, 0)})}));
    USERDEFINEDTYPE type = make_type("PALETTE", 8, {place_field("a", name, atomictype, 1, 8, 0)});
    void* member = nullptr;
    NTREE node;
    initNTree(&node);
    node.userdefinedtype = &type;
    node.data = &member;
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    CHECK(castNodeStructureComponentDatatoFloat(&mallocs, &node, "a") == nullptr);
    CHECK(castNodeStructureComponentDatatoDouble(&mallocs, &node, "a") == nullptr);
    CHECK(castNodeStructureComponentDatatoShort(&mallocs, &node, "a") == nullptr);
    freeMallocLogList(&mallocs);
    freeUserDefinedType(&type);
}

TEST_CASE("a structure is not received for a member whose type is named as an atomic type", "[receive-checks]")
{
    const auto codec = GENERATE(as<decltype(&xdrUserDefinedData)>{}, xdrUserDefinedData, xdrUserDefinedDataPut);
    const bool structure = GENERATE(true, false);
    const char* named = GENERATE("int", "void");
    USERDEFINEDTYPELIST types;
    initUserDefinedTypeList(&types);
    addUserDefinedType(&types, make_type("VALUE", 1, {place_field("x", "char", UDA_TYPE_CHAR, 0, 1, 0)}));
    const int atomic = std::strcmp(named, "int") == 0 ? UDA_TYPE_LONG : UDA_TYPE_VOID;
    USERDEFINEDTYPE type = make_type("HOLDER", sizeof(void*), {make_field("a", named, atomic, 1, sizeof(void*), 0)});

    std::vector<char> buffer(1024);
    XDR wire;
    xdrmem_create(&wire, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
    const auto put = [&wire](int value) { REQUIRE(xdr_int(&wire, &value)); };
    for (const int value : {1, 1, 1}) put(value);    // the holder has data: one element of one byte
    char name[10];
    std::strcpy(name, structure ? "VALUE" : "int");
    char* text = name;
    REQUIRE(xdr_string(&wire, &text, 100));
    for (const int value : {0, 1, 120}) put(value);
    xdr_setpos(&wire, 0);
    wire.x_op = XDR_DECODE;

    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    void* member = nullptr;
    void* data = &member;
    NTREE* tree = nullptr;
    const int rc =
        codec(&wire, &mallocs, &structs, &types, &type, &data, 0, 0, nullptr, 0, &tree, 7, UDA_MALLOC_SOURCE_NONE);
    CHECK((rc != 0) == !(structure && atomic == UDA_TYPE_LONG));
    if (rc != 0) CHECK((member != nullptr) == (atomic == UDA_TYPE_VOID));    // there is no data for a long
    xdr_destroy(&wire);
    freeMallocLogList(&mallocs);
    freeUserDefinedType(&type);
    freeUserDefinedTypeList(&types);
}

TEST_CASE("members of the same name are read as one of them", "[receive-checks]")
{
    // As from a netCDF group, whose attributes and variables may have the same name
    struct Members
    {
        double single;
        int* several;
        void* structure;
        float number;
    };
    USERDEFINEDTYPE type =
        make_type("GROUP", sizeof(Members),
                  {place_field("a", "int", UDA_TYPE_INT, 1, sizeof(int*), offsetof(Members, several)),
                   place_field("a", "double", UDA_TYPE_DOUBLE, 0, sizeof(double), offsetof(Members, single)),
                   place_field("b", "OTHER", UDA_TYPE_UNKNOWN, 1, sizeof(void*), offsetof(Members, structure)),
                   place_field("b", "float", UDA_TYPE_FLOAT, 0, sizeof(float), offsetof(Members, number))});
    CHECK(definitions_received({make_type("OTHER", 4, {place_field("x", "int", UDA_TYPE_INT, 0, 4, 0)}),
                                make_type("GROUP", sizeof(Members), {place_field("a", "int", UDA_TYPE_INT, 0, 4, 0),
                                                                     place_field("a", "int", UDA_TYPE_INT, 0, 4, 4)})}));

    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    auto several = static_cast<int*>(malloc(3 * sizeof(int)));
    for (int i = 0; i < 3; ++i) several[i] = i + 1;
    addMalloc(&mallocs, several, 3, sizeof(int), "int");
    Members members = {0.5, several, nullptr, 2.5f};
    NTREE node;
    initNTree(&node);
    node.userdefinedtype = &type;
    node.data = &members;

    REQUIRE(getNodeAtomicCount(&node) == 3);
    char** names = getNodeAtomicNames(&mallocs, &node);
    char** types = getNodeAtomicTypes(&mallocs, &node);
    int* pointers = getNodeAtomicPointers(&mallocs, &node);
    int** shapes = getNodeAtomicShape(&mallocs, &node);
    const char* expected_names[] = {"a", "a", "b"};
    for (int i = 0; i < 3; ++i) {
        const std::string name = expected_names[i];
        CAPTURE(i, name);
        const bool first = name == "a";
        CHECK(names[i] == name);
        CHECK(std::string(types[i]) == (first ? "int" : "float"));
        CHECK(pointers[i] == (first ? 1 : 0));
        CHECK(shapes[i][0] == (first ? 3 : 1));
        CHECK(getNodeStructureComponentData(&mallocs, &node, name.c_str()) ==
              (first ? static_cast<void*>(several) : static_cast<void*>(&members.number)));
        CHECK(getNodeStructureComponentDataCount(&mallocs, &node, name.c_str()) == (first ? 3 : 1));
        CHECK(getNodeStructureComponentDataIsPointer(&mallocs, &node, name.c_str()) == (first ? 1 : 0));
        CHECK(getNodeStructureComponentDataSize(&mallocs, &node, name.c_str()) == 4);
        CHECK(std::string(getNodeStructureComponentDataDataType(&mallocs, &node, name.c_str())) == (first ? "int" : "float"));
    }
    freeMallocLogList(&mallocs);
    freeUserDefinedType(&type);

    // A pointer to one, and an array held by value: the array is not described with the data of the pointer
    COMPOUNDFIELD array = place_field("a", "double", UDA_TYPE_DOUBLE, 0, sizeof(double), 8);
    array.count = 100;
    array.rank = 1;
    array.shape = static_cast<int*>(malloc(sizeof(int)));
    array.shape[0] = 100;
    type = make_type("GROUP", 808, {place_field("a", "long long *", UDA_TYPE_LONG64, 1, 8, 0), array});
    std::vector<char> group(808);
    auto one = static_cast<long long*>(malloc(sizeof(long long)));
    *one = 7;
    std::memcpy(group.data(), &one, sizeof(one));
    initLogMallocList(&mallocs);
    addMalloc(&mallocs, one, 1, sizeof(long long), "long long");
    node.data = group.data();
    for (int i = 0; i < 2; ++i) {
        CHECK(std::string(getNodeAtomicTypes(&mallocs, &node)[i]) == "long long *");
        CHECK(getNodeAtomicShape(&mallocs, &node)[i][0] == 1);
    }
    CHECK(getNodeStructureComponentData(&mallocs, &node, "a") == one);
    freeMallocLogList(&mallocs);
    freeUserDefinedType(&type);
}

TEST_CASE("a member with the name of its structure is read by that name", "[receive-checks]")
{
    // As from a netCDF group that has an attribute (atomic) or a variable (a structure) of its own name
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    auto extents = static_cast<int*>(malloc(2 * sizeof(int)));    // freed with the log
    extents[0] = 2;
    extents[1] = 3;
    auto values = static_cast<double*>(malloc(6 * sizeof(double)));
    for (int i = 0; i < 6; ++i) values[i] = i;
    addMalloc2(&mallocs, values, 6, sizeof(double), "double *", 2, extents);

    USERDEFINEDTYPE hold = make_type("HOLD", 8, {place_field("a", "T", UDA_TYPE_UNKNOWN, 1, 8, 0)});
    NTREE outer, inner;
    initNTree(&outer);
    initNTree(&inner);
    NTREE* child = &inner;
    outer.userdefinedtype = &hold;
    outer.branches = 1;
    outer.children = &child;
    inner.parent = &outer;
    strcpy(inner.name, "a");

    SECTION("an atomic member")
    {
        USERDEFINEDTYPE type = make_type("T", 8, {place_field("a", "double *", UDA_TYPE_DOUBLE, 1, 8, 0)});
        inner.userdefinedtype = &type;
        inner.data = &values;
        void* held = &values;
        outer.data = &held;
        // From the structure, from the one that holds it, and by both names
        for (const auto& [from, name] : {std::pair{&inner, "a"}, {&outer, "a"}, {&outer, "a.a"}, {&inner, "a.a"}}) {
            CAPTURE(name, from == &inner);
            CHECK(getNodeStructureComponentData(&mallocs, from, name) == values);
            CHECK(getNodeStructureComponentDataCount(&mallocs, from, name) == 6);
            CHECK(getNodeStructureComponentDataRank(&mallocs, from, name) == 2);
            const int* shape = getNodeStructureComponentDataShape(&mallocs, from, name);
            REQUIRE(shape != nullptr);
            CHECK((shape[0] == 2 && shape[1] == 3));
            CHECK(getNodeStructureComponentDataIsPointer(&mallocs, from, name) == 1);
            CHECK(getNodeStructureComponentDataSize(&mallocs, from, name) == sizeof(double));
            CHECK(std::string(getNodeStructureComponentDataDataType(&mallocs, from, name)) == "double *");
        }
        freeUserDefinedType(&type);
    }
    SECTION("a member that is a structure")
    {
        USERDEFINEDTYPE type = make_type("T", 16, {place_field("n", "int", UDA_TYPE_INT, 0, 4, 0),
                                                   place_field("a", "OTHER", UDA_TYPE_UNKNOWN, 1, 8, 8)});
        inner.userdefinedtype = &type;
        void* data[2] = {nullptr, values};
        inner.data = data;
        for (NTREE* from : {&inner, &outer}) {    // the outer structure, as before, and nothing of its member
            CHECK(getNodeStructureComponentData(&mallocs, from, "a") == data);
            CHECK(getNodeStructureComponentDataCount(&mallocs, from, "a") == 1);
            CHECK(getNodeStructureComponentDataRank(&mallocs, from, "a") == 0);
            CHECK(getNodeStructureComponentDataShape(&mallocs, from, "a") == nullptr);
            CHECK(getNodeStructureComponentDataIsPointer(&mallocs, from, "a") == 0);
            CHECK(getNodeStructureComponentDataSize(&mallocs, from, "a") == 0);
            CHECK(getNodeStructureComponentDataDataType(&mallocs, from, "a") == nullptr);
        }
        freeUserDefinedType(&type);
    }
    freeMallocLogList(&mallocs);
    freeUserDefinedType(&hold);
}

TEST_CASE("a member whose name has a dot is not read as a path", "[receive-checks]")
{
    // netCDF allows such names. The structure also holds one named a, with a member b
    const char* name = GENERATE("a.b", "a/b");
    CAPTURE(name);
    COMPOUNDFIELD array = place_field(name, "double", UDA_TYPE_DOUBLE, 0, sizeof(double), 0);
    array.count = 10;
    array.rank = 1;
    array.shape = static_cast<int*>(malloc(sizeof(int)));
    array.shape[0] = 10;
    USERDEFINEDTYPE holder = make_type("HOLDER", 88, {array, place_field("a", "T", UDA_TYPE_UNKNOWN, 1, 8, 80)});
    USERDEFINEDTYPE held = make_type("T", 4, {place_field("b", "int", UDA_TYPE_INT, 0, 4, 0)});
    double data[11] = {};
    int number = 7;
    NTREE outer, inner;
    initNTree(&outer);
    initNTree(&inner);
    NTREE* child = &inner;
    outer.userdefinedtype = &holder;
    outer.data = data;
    outer.branches = 1;
    outer.children = &child;
    inner.userdefinedtype = &held;
    inner.data = &number;
    inner.parent = &outer;
    strcpy(inner.name, "a");

    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    CHECK(getNodeAtomicShape(&mallocs, &outer)[0][0] == 10);
    CHECK(findNTreeStructureComponent(&mallocs, &outer, name) == &outer);
    CHECK(getNodeStructureComponentData(&mallocs, &outer, name) == data);
    CHECK(getNodeStructureComponentDataCount(&mallocs, &outer, name) == 10);
    CHECK(std::string(getNodeStructureComponentDataDataType(&mallocs, &outer, name)) == "double");

    strcpy(holder.compoundfield[0].name, "c");    // and without such a member it is a path
    CHECK(getNodeStructureComponentData(&mallocs, &outer, name) == &number);
    freeMallocLogList(&mallocs);
    freeUserDefinedType(&holder);
    freeUserDefinedType(&held);
}

TEST_CASE("a member array of several dimensions is read from a header file", "[receive-checks]")
{
    char name[] = "/tmp/uda_header_XXXXXX";
    const int fd = mkstemp(name);
    REQUIRE(fd >= 0);
    close(fd);
    FILE* file = std::fopen(name, "w");
    REQUIRE(file != nullptr);
    std::fputs("#define NSTR 3\n"
               "#define LSTR 56\n"
               "typedef struct ARRAYS {\n"
               "    int one[5];\n"
               "    short two[2][3];\n"
               "    STRING text[NSTR][LSTR];\n"
               "    double three[2][3][4];\n"
               "    int last;\n"
               "} ARRAYS;\n",
               file);
    std::fclose(file);
    struct Arrays
    {
        int one[5];
        short two[2][3];
        char text[3][56];
        double three[2][3][4];
        int last;
    };

    USERDEFINEDTYPELIST types;
    initUserDefinedTypeList(&types);
    REQUIRE(parseIncludeFile(&types, name) == 0);
    std::remove(name);
    REQUIRE(types.listCount == 1);
    const USERDEFINEDTYPE& type = types.userdefinedtype[0];
    CHECK(type.size == sizeof(Arrays));
    REQUIRE(type.fieldcount == 5);
    const std::vector<int> shapes[] = {{5}, {3, 2}, {56, 3}, {4, 3, 2}, {}};
    const int counts[] = {5, 6, 168, 24, 1};
    const size_t offsets[] = {offsetof(Arrays, one), offsetof(Arrays, two), offsetof(Arrays, text),
                              offsetof(Arrays, three), offsetof(Arrays, last)};
    for (int i = 0; i < type.fieldcount; ++i) {
        const COMPOUNDFIELD& field = type.compoundfield[i];
        CAPTURE(field.name);
        CHECK(std::vector<int>(field.shape, field.shape + field.rank) == shapes[i]);
        CHECK(field.count == counts[i]);
        CHECK(field.offset == static_cast<int>(offsets[i]));
    }
    freeUserDefinedTypeList(&types);
}

TEST_CASE("the shape of a member array has no more elements than its count", "[receive-checks]")
{
    // Numbers, and strings of a fixed length, whose count includes the terminators
    const bool text = GENERATE(false, true);
    for (const auto& shape : shapes_of_six()) {
        CAPTURE(text, shape.extents);
        COMPOUNDFIELD field = text ? place_field("a", "STRING", UDA_TYPE_STRING, 0, 1, 0)
                                   : place_field("a", "double", UDA_TYPE_DOUBLE, 0, 8, 0);
        field.count = 6;
        field.rank = static_cast<int>(shape.extents.size());
        field.shape = static_cast<int*>(malloc(field.rank * sizeof(int)));
        std::memcpy(field.shape, shape.extents.data(), field.rank * sizeof(int));
        // No strings, or strings of no length, are refused when the other extents are more than the structure holds
        const bool empty = std::count(shape.extents.begin(), shape.extents.end(), 0) > 0;
        CHECK(definitions_received({make_type("SHAPED", 6 * (text ? 1 : 8), {field})}) == (shape.received && !(text && empty)));
    }
    // A member that is a pointer has a count of one, whatever it leads to
    COMPOUNDFIELD pointer = place_field("a", "double *", UDA_TYPE_DOUBLE, 1, sizeof(double*), 0);
    pointer.rank = 2;
    pointer.shape = static_cast<int*>(calloc(2, sizeof(int)));
    pointer.shape[0] = pointer.shape[1] = 3;
    CHECK(definitions_received({make_type("POINTER", sizeof(double*), {pointer})}));
}

TEST_CASE("the shape of an array that a member points to has no more elements than its count", "[receive-checks]")
{
    const auto codec = GENERATE(as<decltype(&xdrUserDefinedData)>{}, xdrUserDefinedData, xdrUserDefinedDataPut);
    enum Kind { NUMBERS, STRINGS, STRUCTURES };
    const Kind kind = GENERATE(NUMBERS, STRINGS, STRUCTURES);
    for (const auto& shape : shapes_of_six()) {
        CAPTURE(kind, shape.extents);
        USERDEFINEDTYPELIST types;
        initUserDefinedTypeList(&types);
        addUserDefinedType(&types,
                           make_type("VALUE", sizeof(int), {place_field("x", "int", UDA_TYPE_INT, 0, sizeof(int), 0)}));
        const char* names[] = {"int", "STRING", "VALUE"};
        const int atomic[] = {UDA_TYPE_INT, UDA_TYPE_STRING, UDA_TYPE_UNKNOWN};
        USERDEFINEDTYPE type =
            make_type("HOLDER", sizeof(void*), {make_field("a", names[kind], atomic[kind], 1, sizeof(void*), 0)});

        std::vector<char> buffer(4096);
        XDR wire;
        xdrmem_create(&wire, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
        const auto put = [&wire](int value) { REQUIRE(xdr_int(&wire, &value)); };
        put(1);    // the holder has data
        put(6);
        if (kind == STRUCTURES) {
            put(sizeof(int));
            char name[] = "VALUE";
            char* text = name;
            REQUIRE(xdr_string(&wire, &text, 100));
        }
        put(static_cast<int>(shape.extents.size()));
        for (const int extent : shape.extents) put(extent);
        for (int i = 0; i < 6; ++i) {
            if (kind == STRUCTURES) put(1);    // it has data
            if (kind == STRINGS) {
                char letters[] = "abc";
                char* text = letters;
                put(sizeof(letters));    // with the terminator
                REQUIRE(xdr_string(&wire, &text, 100));
            } else {
                put(i);
            }
        }
        xdr_setpos(&wire, 0);
        wire.x_op = XDR_DECODE;

        LOGMALLOCLIST mallocs;
        initLogMallocList(&mallocs);
        LOGSTRUCTLIST structs;
        initLogStructList(&structs);
        void* member = nullptr;
        void* data = &member;
        NTREE* tree = nullptr;
        const int rc = codec(&wire, &mallocs, &structs, &types, &type, &data, 0, 0, nullptr, 0, &tree, 7,
                             UDA_MALLOC_SOURCE_NONE);
        CHECK((rc != 0) == shape.received);
        if (rc != 0) {
            REQUIRE(member != nullptr);
            if (kind == STRINGS) {
                CHECK(std::strcmp(static_cast<char**>(member)[5], "abc") == 0);
            } else {
                CHECK(static_cast<int*>(member)[5] == 5);
            }
        }
        xdr_destroy(&wire);
        freeMallocLogList(&mallocs);
        freeUserDefinedType(&type);
        freeUserDefinedTypeList(&types);
    }
}

TEST_CASE("each element of a received array of structures has storage, or is refused", "[receive-checks]")
{
    const auto codec = GENERATE(as<decltype(&xdrUserDefinedData)>{}, xdrUserDefinedData, xdrUserDefinedDataPut);
    const bool first_has_data = GENERATE(true, false);

    USERDEFINEDTYPELIST types;
    initUserDefinedTypeList(&types);
    addUserDefinedType(&types, point_type());
    USERDEFINEDTYPE holder_type = make_type(
        "HOLDER", sizeof(Holder), {make_field("points", "POINT", UDA_TYPE_UNKNOWN, 1, sizeof(Point*), 0)});

    std::vector<char> buffer(1024);
    XDR wire;
    xdrmem_create(&wire, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
    const auto put = [&wire](int value) { REQUIRE(xdr_int(&wire, &value)); };
    put(1);    // the holder has data
    put(2);    // two points
    put(sizeof(Point));
    char name[] = "POINT";
    char* text = name;
    REQUIRE(xdr_string(&wire, &text, 100));
    put(0);    // rank
    if (first_has_data) {
        put(1);
        put(11);
        put(0);    // no text
    } else {
        put(0);
    }
    put(1);
    put(22);
    put(0);
    xdr_setpos(&wire, 0);
    wire.x_op = XDR_DECODE;

    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    Holder out = {nullptr};
    void* data = &out;
    NTREE* tree = nullptr;
    const int rc = codec(&wire, &mallocs, &structs, &types, &holder_type, &data, 0, 0, nullptr, 0, &tree, 7,
                         UDA_MALLOC_SOURCE_NONE);
    CHECK((rc != 0) == first_has_data);
    if (first_has_data) {
        REQUIRE(tree != nullptr);
        CHECK(tree->branches == 2);
        CHECK(out.points[1].x == 22);
    }
    xdr_destroy(&wire);
    freeMallocLogList(&mallocs);
    freeUserDefinedType(&holder_type);
    freeUserDefinedTypeList(&types);
}

TEST_CASE("a member that the received definition does not list reads as null", "[receive-checks]")
{
    // The test is registered with an allocator that fills new storage, so that a member left as it was is not null
    const auto codec = GENERATE(as<decltype(&xdrUserDefinedData)>{}, xdrUserDefinedData, xdrUserDefinedDataPut);
    USERDEFINEDTYPELIST types;
    initUserDefinedTypeList(&types);
    USERDEFINEDTYPE type =
        make_type("POINT", sizeof(Point), {make_field("x", "int", UDA_TYPE_INT, 0, sizeof(int), offsetof(Point, x))});

    std::vector<char> buffer(1024);
    XDR wire;
    xdrmem_create(&wire, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
    for (int value : {1, 11}) REQUIRE(xdr_int(&wire, &value));    // it has data, x
    xdr_setpos(&wire, 0);
    wire.x_op = XDR_DECODE;

    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    void* data = nullptr;
    NTREE* tree = nullptr;
    REQUIRE(codec(&wire, &mallocs, &structs, &types, &type, &data, 1, 0, nullptr, 0, &tree, 7,
                  UDA_MALLOC_SOURCE_NONE));
    REQUIRE(data != nullptr);
    CHECK(static_cast<Point*>(data)->x == 11);
    CHECK(static_cast<Point*>(data)->text == nullptr);
    xdr_destroy(&wire);
    freeMallocLogList(&mallocs);
    freeUserDefinedType(&type);
}

namespace {

struct Link
{
    int x;
    Link* next;
};

// A chain of `length` structures, each the only one its parent points to
struct Chain
{
    USERDEFINEDTYPELIST types;
    LOGMALLOCLIST mallocs;
    Link* head = nullptr;

    explicit Chain(int length)
    {
        initUserDefinedTypeList(&types);
        addUserDefinedType(
            &types, make_type("LINK", sizeof(Link),
                              {make_field("x", "int", UDA_TYPE_INT, 0, sizeof(int), offsetof(Link, x)),
                               make_field("next", "LINK", UDA_TYPE_UNKNOWN, 1, sizeof(Link*), offsetof(Link, next))}));
        initLogMallocList(&mallocs);
        for (int i = length; i-- > 0;) {
            auto link = static_cast<Link*>(calloc(1, sizeof(Link)));
            link->x = i;
            link->next = head;
            addMalloc(&mallocs, link, 1, sizeof(Link), "LINK");
            head = link;
        }
    }
    ~Chain()
    {
        freeMallocLogList(&mallocs);
        freeUserDefinedTypeList(&types);
    }
};

// The number of links that are sent and received again, or -1 when either is refused
int links_received(decltype(&xdrUserDefinedData) codec, int length)
{
    Chain chain(length);
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    std::vector<char> buffer(64 * 1024);
    XDR wire;
    xdrmem_create(&wire, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
    void* data = chain.head;
    NTREE* tree = nullptr;
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    int found = -1;
    if (codec(&wire, &chain.mallocs, &structs, &chain.types, &chain.types.userdefinedtype[0], &data, 1, 0, nullptr, 0,
              &tree, 7, UDA_MALLOC_SOURCE_NONE)) {
        xdr_setpos(&wire, 0);
        wire.x_op = XDR_DECODE;
        data = nullptr;
        if (codec(&wire, &mallocs, &structs, &chain.types, &chain.types.userdefinedtype[0], &data, 1, 0, nullptr, 0,
                  &tree, 7, UDA_MALLOC_SOURCE_NONE)) {
            found = 0;
            for (auto link = static_cast<Link*>(data); link != nullptr && link->x == found; link = link->next) ++found;
        }
    }
    xdr_destroy(&wire);
    freeMallocLogList(&mallocs);
    return found;
}

} // namespace

TEST_CASE("a chain of structures as deep as is allowed is received whole, also after one that is too deep",
          "[receive-checks]")
{
    const auto codec = GENERATE(as<decltype(&xdrUserDefinedData)>{}, xdrUserDefinedData, xdrUserDefinedDataPut);
    CHECK(links_received(codec, MAXRECURSIVEDEPTH) == MAXRECURSIVEDEPTH);
    for (int i = 0; i < 5; ++i) CHECK(links_received(codec, MAXRECURSIVEDEPTH + 10) == -1);
    CHECK(links_received(codec, MAXRECURSIVEDEPTH) == MAXRECURSIVEDEPTH);
}

namespace {

// A data block of `count` points, and the definitions it is sent with
struct SentPoints
{
    USERDEFINEDTYPELIST* types = nullptr;
    LOGMALLOCLIST mallocs;
    DATA_BLOCK block;

    explicit SentPoints(int count)
    {
        getInitialUserDefinedTypeList(&types);
        addUserDefinedType(types, point_type());
        initLogMallocList(&mallocs);
        auto points = static_cast<Point*>(calloc(count, sizeof(Point)));
        for (int i = 0; i < count; ++i) points[i].x = i;
        addMalloc(&mallocs, points, count, sizeof(Point), "POINT");
        initDataBlock(&block);
        block.data_type = UDA_TYPE_COMPOUND;
        block.data_n = count;
        block.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
        block.opaque_count = 1;
        block.opaque_block = findUserDefinedType(types, "POINT", 0);
        block.data = reinterpret_cast<char*>(points);
    }
    ~SentPoints()
    {
        freeMallocLogList(&mallocs);
        freeUserDefinedTypeList(types);
        free(types);
    }
    USERDEFINEDTYPE* carrier() const { return findUserDefinedType(types, "SARRAY", 0); }
};

DATA_BLOCK announced(int count)
{
    DATA_BLOCK block;
    initDataBlock(&block);
    block.data_type = UDA_TYPE_COMPOUND;
    block.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    block.data_n = count;
    return block;
}

// Receive the points as the client does: each of several records is skipped to by the decoder
int receive_points(const std::vector<char>& message, DATA_BLOCK* block, unsigned int flags = 0)
{
    // The first record of the reply is the data block, which the stream starts in
    std::vector<char> with_first = {static_cast<char>(0x80), 0, 0, 4, 0, 0, 0, 0};
    with_first.insert(with_first.end(), message.begin(), message.end());
    Stream in(with_first);
    return run(in, UDA_PROTOCOL_STRUCTURES, XDR_RECEIVE, block, nullptr, nullptr, flags);
}

void free_points(DATA_BLOCK* block)
{
    auto general = static_cast<GENERAL_BLOCK*>(block->opaque_block);
    freeMallocLogList(general->logmalloclist);
    free(general->logmalloclist);
    freeUserDefinedTypeList(general->userdefinedtypelist);
    free(general->userdefinedtypelist);
    freeUserDefinedType(general->userdefinedtype);
    free(general->userdefinedtype);
    free(general);
    udaSetFullNTree(nullptr);
}

void check_points(DATA_BLOCK* block, int count)
{
    REQUIRE(block->opaque_block != nullptr);
    auto sarray = static_cast<SARRAY*>(reinterpret_cast<NTREE*>(block->data)->data);
    REQUIRE(sarray->count == count);
    CHECK(static_cast<Point*>(sarray->data)[count - 1].x == count - 1);
    free_points(block);
}

} // namespace

TEST_CASE("structured data is received in its carrier, and a carrier of another layout is refused", "[receive-checks]")
{
    const int count = GENERATE(1, 5000);
    SentPoints sent(count);
    REQUIRE(sent.carrier() != nullptr);
    COMPOUNDFIELD* members = sent.carrier()->compoundfield;    // count, rank, shape, data, type
    REQUIRE(std::strcmp(members[3].name, "data") == 0);
    int expected = count;
    bool valid = false;

    SECTION("as every release sends it") { valid = true; }
    SECTION("with a number of structures that was not announced") { expected = count + 1; }
    SECTION("with a number in the place of a pointer")
    {
        std::strcpy(members[3].type, "long long");
        members[3].atomictype = UDA_TYPE_LONG64;
        members[3].pointer = 0;
    }

    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_STRUCTURES, XDR_SEND, &sent.block, &sent.mallocs, sent.types) == 0);
    DATA_BLOCK received = announced(expected);
    const int err = receive_points(out.message(), &received);
    CHECK((err == 0) == valid);
    if (err == 0) {
        if (valid) check_points(&received, count);
    } else {
        CHECK(received.opaque_block == nullptr);
    }
}

TEST_CASE("a structured put without a count or a name is received, and a carrier of another layout is refused",
          "[receive-checks]")
{
    // The one kind of structured put that a server accepts: the number of structures is only in the malloc log
    const int count = GENERATE(1, 5000);
    const bool valid = GENERATE(true, false);
    SentPoints sent(count);
    if (!valid) {    // a number in the place of the data pointer
        COMPOUNDFIELD& member = sent.carrier()->compoundfield[3];
        std::strcpy(member.type, "long long");
        member.atomictype = UDA_TYPE_LONG64;
        member.pointer = 0;
    }
    PUTDATA_BLOCK block;
    initIdamPutDataBlock(&block);
    block.data_type = UDA_TYPE_COMPOUND;
    block.data = sent.block.data;
    block.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    block.opaque_count = 1;
    block.opaque_block = sent.block.opaque_block;
    PUTDATA_BLOCK_LIST list = {1, 1, &block};
    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_PUTDATA_BLOCK_LIST, XDR_SEND, &list, &sent.mallocs, sent.types) == 0);

    Stream in(out.message());
    PUTDATA_BLOCK_LIST received;
    initPutDataBlockList(&received);
    const int err = run(in, UDA_PROTOCOL_PUTDATA_BLOCK_LIST, XDR_RECEIVE, &received);
    CHECK((err == 0) == valid);
    if (valid) {
        REQUIRE(received.blockCount == 1);
        auto data_block = reinterpret_cast<DATA_BLOCK*>(const_cast<char*>(received.putDataBlock[0].data));
        auto tree = reinterpret_cast<NTREE*>(data_block->data);
        REQUIRE(tree->branches == count);
        for (const int i : {0, count - 1}) CHECK(static_cast<Point*>(tree->children[i]->data)->x == i);
        free_points(data_block);
        free(data_block);
    } else if (err != 0) {
        CHECK(received.blockCount == 0);
    }
    freePutDataBlockList(&received);
}

TEST_CASE("a serialised data object is received, and one that is not whole is refused", "[receive-checks]")
{
    const int count = GENERATE(1, 5000);
    SentPoints sent(count);
    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_STRUCTURES, XDR_SEND, &sent.block, &sent.mallocs, sent.types,
                PRIVATEFLAG_XDROBJECT) == 0);
    DATA_BLOCK received = announced(count);
    // Words: the length of the first record, the package type, then the length of the second and the size of the object
    constexpr size_t OBJECT_SIZE = 2;

    SECTION("whole, and unpacked")
    {
        REQUIRE(receive_points(out.message(), &received) == 0);
        check_points(&received, count);
    }
    SECTION("whole, to be forwarded")
    {
        REQUIRE(receive_points(out.message(), &received, PRIVATEFLAG_XDROBJECT) == 0);
        CHECK(received.opaque_type == UDA_OPAQUE_TYPE_XDROBJECT);
        CHECK(received.opaque_count > 0);
        free(received.opaque_block);
    }
    SECTION("not whole")
    {
        const unsigned int flags = GENERATE(0u, static_cast<unsigned int>(PRIVATEFLAG_XDROBJECT));
        const int stated = GENERATE(-1, INT_MAX);
        CHECK(receive_points(out.message({{OBJECT_SIZE, stated}}), &received, flags) != 0);
        CHECK(received.opaque_block == nullptr);
    }
}

TEST_CASE("structured data sent as a file is received, and a file that is not whole is an error", "[receive-checks]")
{
    // As between servers: 20000 structures need more than one of the 100 kB blocks that a file is sent in
    const int count = GENERATE(1, 20000);
    const unsigned int flags = GENERATE(0u, static_cast<unsigned int>(PRIVATEFLAG_XDRFILE));    // unpacked, or forwarded
    SentPoints sent(count);
    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_STRUCTURES, XDR_SEND, &sent.block, &sent.mallocs, sent.types, PRIVATEFLAG_XDRFILE) == 0);
    auto message = out.message();
    DATA_BLOCK received = announced(count);
    const auto next_descriptor = [] {
        const int fd = dup(0);
        close(fd);
        return fd;
    };
    const int descriptor = next_descriptor();

    SECTION("whole")
    {
        REQUIRE(receive_points(message, &received, flags) == 0);
        if (flags == 0) {
            check_points(&received, count);
        } else {
            CHECK(received.opaque_type == UDA_OPAQUE_TYPE_XDRFILE);
            REQUIRE(received.opaque_block != nullptr);
            CHECK(remove(static_cast<const char*>(received.opaque_block)) == 0);
            free(received.opaque_block);
        }
    }
    SECTION("not whole")
    {
        message.resize(message.size() - GENERATE(100, 400));
        CHECK(receive_points(message, &received, flags) != 0);
        CHECK(received.opaque_block == nullptr);
    }
    CHECK(next_descriptor() == descriptor);
}

TEST_CASE("a file of any size is followed by the next message", "[receive-checks]")
{
    // A file is sent in blocks of 100 kB: a size of a whole number of blocks is no different from any other
    const size_t size = GENERATE(0u, 4u, 102399u, 102400u, 102401u, 204799u, 204800u, 204801u);
    std::string contents(size, '\0');
    for (size_t i = 0; i < size; ++i) {
        contents[i] = static_cast<char>(i % 251);
    }
    const auto temporary_file = [] {
        char name[] = "/tmp/uda_file_XXXXXX";
        const int fd = mkstemp(name);
        REQUIRE(fd >= 0);
        close(fd);
        return std::string(name);
    };
    const std::string from = temporary_file();
    const std::string to = temporary_file();
    FILE* file = std::fopen(from.c_str(), "wb");
    REQUIRE(file != nullptr);
    REQUIRE(std::fwrite(contents.data(), 1, size, file) == size);
    std::fclose(file);

    Stream out;
    CHECK(sendXDRFile(&out.xdrs, from.c_str()) == 0);
    int next = 12345;
    REQUIRE(xdr_int(&out.xdrs, &next));

    std::vector<char> message = {static_cast<char>(0x80), 0, 0, 4, 0, 0, 0, 0};    // the record before the file
    const auto records = out.message();
    message.insert(message.end(), records.begin(), records.end());
    Stream in(message);
    CHECK(receiveXDRFile(&in.xdrs, to.c_str()) == 0);
    std::string received(size + 1, '\0');
    file = std::fopen(to.c_str(), "rb");
    REQUIRE(file != nullptr);
    received.resize(std::fread(&received[0], 1, received.size(), file));
    std::fclose(file);
    CHECK((received == contents));

    next = 0;
    CHECK(xdrrec_skiprecord(&in.xdrs));
    CHECK(xdr_int(&in.xdrs, &next));
    CHECK(next == 12345);

    std::remove(from.c_str());
    std::remove(to.c_str());
}

TEST_CASE("a file that cannot be read whole is not received as whole", "[receive-checks]")
{
    // A directory can be opened, and not read
    Stream out;
    CHECK(sendXDRFile(&out.xdrs, "/tmp") != 0);
    std::vector<char> message = {static_cast<char>(0x80), 0, 0, 4, 0, 0, 0, 0};    // the record before the file
    const auto record = out.message();
    message.insert(message.end(), record.begin(), record.end());
    Stream in(message);
    char name[] = "/tmp/uda_file_XXXXXX";
    const int fd = mkstemp(name);
    REQUIRE(fd >= 0);
    close(fd);
    CHECK(receiveXDRFile(&in.xdrs, name) != 0);
    std::remove(name);
}

TEST_CASE("a received XML document has room for its terminator", "[receive-checks]")
{
    const size_t length = GENERATE(14u, 22u, 38u, 5000000u);
    std::string xml(length, 'x');
    DATA_BLOCK sent;
    initDataBlock(&sent);
    sent.data_type = UDA_TYPE_COMPOUND;
    sent.data_n = 1;
    sent.opaque_type = UDA_OPAQUE_TYPE_XML_DOCUMENT;
    sent.opaque_count = static_cast<int>(length) + 1;
    sent.opaque_block = &xml[0];
    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_META, XDR_SEND, &sent) == 0);

    std::vector<char> message = {static_cast<char>(0x80), 0, 0, 4, 0, 0, 0, 0};
    const auto record = out.message();
    message.insert(message.end(), record.begin(), record.end());
    Stream in(message);
    DATA_BLOCK received = sent;
    received.opaque_block = nullptr;
    REQUIRE(run(in, UDA_PROTOCOL_META, XDR_RECEIVE, &received) == 0);
    REQUIRE(received.opaque_block != nullptr);
    CHECK(static_cast<char*>(received.opaque_block) == xml);
    // The decoder accepts one more character than the stated count, and a terminator
    CHECK(usable_size(received.opaque_block) >= length + 3);
    free(received.opaque_block);
}

TEST_CASE("the text of a received structure definition is terminated", "[receive-checks]")
{
    const int length = GENERATE(16, 24, 40);
    USERDEFINEDTYPELIST types;
    initUserDefinedTypeList(&types);
    USERDEFINEDTYPE sent = point_type();
    std::string image(length, 'i');
    sent.image = &image[0];
    sent.imagecount = length;
    std::vector<char> buffer(4096);
    XDR wire;
    xdrmem_create(&wire, buffer.data(), static_cast<u_int>(buffer.size()), XDR_ENCODE);
    REQUIRE(xdr_userdefinedtype(&wire, &types, &sent));
    xdr_setpos(&wire, 0);
    wire.x_op = XDR_DECODE;
    USERDEFINEDTYPE received;
    initUserDefinedType(&received);
    REQUIRE(xdr_userdefinedtype(&wire, &types, &received));
    REQUIRE(received.imagecount == length);
    REQUIRE(usable_size(received.image) > static_cast<size_t>(length));
    CHECK(received.image == image);
    xdr_destroy(&wire);
    freeUserDefinedType(&received);
    sent.image = nullptr;
    freeUserDefinedType(&sent);
}

TEST_CASE("the legacy protocol does not count requests that it does not receive", "[receive-checks]")
{
    std::vector<REQUEST_DATA> requests(1);
    initRequestData(&requests[0]);
    REQUEST_BLOCK sent = {1, requests.data()};
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    constexpr int legacy = 6;
    Stream out;
    REQUIRE(protocol2(&out.xdrs, UDA_PROTOCOL_REQUEST_BLOCK, XDR_SEND, nullptr, nullptr, nullptr, &sent, legacy, &structs,
                      0, UDA_MALLOC_SOURCE_NONE) == 0);
    std::vector<char> message = {static_cast<char>(0x80), 0, 0, 4, 0, 0, 0, 0};
    const auto record = out.message();
    message.insert(message.end(), record.begin(), record.end());
    Stream whole(message);
    REQUEST_BLOCK received;
    initRequestBlock(&received);
    CHECK(protocol(&whole.xdrs, UDA_PROTOCOL_REQUEST_BLOCK, XDR_RECEIVE, nullptr, nullptr, nullptr, &received, legacy,
                   &structs, nullptr, 0, UDA_MALLOC_SOURCE_NONE) != 0);
    CHECK(received.num_requests == 0);
    CHECK(received.requests == nullptr);
}

TEST_CASE("a data object is received, and one that is not whole is refused", "[receive-checks]")
{
    char content[] = "content";
    char digest[] = "digest";
    DATA_OBJECT sent = {};
    sent.objectSize = sizeof(content);
    sent.object = content;
    sent.hashLength = sizeof(digest);
    sent.md = digest;
    Stream out;
    REQUIRE(run(out, UDA_PROTOCOL_DATAOBJECT, XDR_SEND, &sent) == 0);
    DATA_OBJECT received = {};

    SECTION("as sent")
    {
        Stream in(out.message());
        REQUIRE(run(in, UDA_PROTOCOL_DATAOBJECT, XDR_RECEIVE, &received) == 0);
        CHECK(std::strcmp(received.object, content) == 0);
        CHECK(std::strcmp(received.md, digest) == 0);
    }
    SECTION("with another size, for which there may be no storage")
    {
        Stream in(out.message({{1, GENERATE(1000, INT_MAX, -1)}}));
        CHECK(run(in, UDA_PROTOCOL_DATAOBJECT, XDR_RECEIVE, &received) != 0);
    }
    free(received.object);
    free(received.md);
}
