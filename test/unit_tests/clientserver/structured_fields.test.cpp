// Which fields of a structure are sent and received: the real reply codec sends a definition and data with every field
// between two known ones, so a field that one side leaves out and the other expects shows in what follows it.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <clientserver/errorLog.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>
#include <structures/genStructs.h>
#include <structures/struct.h>
#include <structures/xdrUserDefinedData.h>

#include <complex>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr unsigned long long LARGE = 0xFEDCBA9876543210ULL;

struct Wire
{
    std::vector<char> buf;
    XDR xdrs;
    Wire() : buf(64 * 1024, 0) { xdrmem_create(&xdrs, buf.data(), static_cast<u_int>(buf.size()), XDR_ENCODE); }
    ~Wire() { xdr_destroy(&xdrs); }
    std::vector<char> sent() { return {buf.begin(), buf.begin() + xdr_getpos(&xdrs)}; }
    void rewind_for_decode()
    {
        xdr_setpos(&xdrs, 0);
        xdrs.x_op = XDR_DECODE;
    }
};

COMPOUNDFIELD field(const char* name, const char* type, int atomictype, int pointer, int count, int size, size_t offset)
{
    COMPOUNDFIELD f;
    initCompoundField(&f);
    std::strcpy(f.name, name);
    std::strcpy(f.type, type);
    f.atomictype = atomictype;
    f.pointer = pointer;
    f.rank = count > 1 ? 1 : 0;
    f.count = count;
    f.size = size;
    f.offset = static_cast<int>(offset);
    f.alignment = getalignmentof(type);    // as plugins do: with another value the receiver lays the structure out again
    if (f.rank == 1) {
        f.shape = static_cast<int*>(malloc(sizeof(int)));
        f.shape[0] = count;
    }
    return f;
}

struct Unsigned64
{
    int before;
    unsigned long long scalar;
    unsigned long long array[3];
    unsigned long long* pointer;
    void* opaque;
    int after;
};

// The definition of Unsigned64, or of the same layout without its unsigned long long fields
void define(USERDEFINEDTYPELIST* types, bool with_ulong64 = true, bool with_opaque = true)
{
    const char* const type = "unsigned long long";
    USERDEFINEDTYPE t;
    initUserDefinedType(&t);
    std::strcpy(t.name, "UNSIGNED64");
    t.size = sizeof(Unsigned64);
    addCompoundField(&t, field("before", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(Unsigned64, before)));
    if (with_ulong64) {
        addCompoundField(&t, field("scalar", type, UDA_TYPE_UNSIGNED_LONG64, 0, 1, 8, offsetof(Unsigned64, scalar)));
        addCompoundField(&t, field("array", type, UDA_TYPE_UNSIGNED_LONG64, 0, 3, 8, offsetof(Unsigned64, array)));
        addCompoundField(&t, field("pointer", "unsigned long long *", UDA_TYPE_UNSIGNED_LONG64, 1, 1, sizeof(void*), offsetof(Unsigned64, pointer)));
    }
    if (with_opaque) {
        addCompoundField(&t, field("opaque", "void", UDA_TYPE_UNKNOWN, 1, 1, sizeof(void*), offsetof(Unsigned64, opaque)));
    }
    addCompoundField(&t, field("after", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(Unsigned64, after)));
    addUserDefinedType(types, t);
}

int run(XDR* xdrs, LOGMALLOCLIST* mallocs, USERDEFINEDTYPELIST* types, void* data, int protocol, NTREE** tree)
{
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    return xdrUserDefinedData(xdrs, mallocs, &structs, types, findUserDefinedType(types, "UNSIGNED64", 0), &data, 0, 0,
                              nullptr, 0, tree, protocol, UDA_MALLOC_SOURCE_NONE);
}

unsigned long long* logged_values(LOGMALLOCLIST* mallocs, int count)
{
    auto values = static_cast<unsigned long long*>(malloc(count * sizeof(unsigned long long)));    // freed with the log
    for (int i = 0; i < count; ++i) values[i] = LARGE + i;
    addMalloc(mallocs, values, count, sizeof(unsigned long long), "unsigned long long");
    return values;
}

} // namespace

TEST_CASE("unsigned long long is an atomic type under each of its names", "[structured-fields]")
{
    CHECK(gettypeof("unsigned long long") == UDA_TYPE_UNSIGNED_LONG64);
    CHECK(gettypeof("ULONG64") == UDA_TYPE_UNSIGNED_LONG64);
    CHECK(gettypeof("unsigned long64") == UDA_TYPE_UNSIGNED_LONG64);
}

TEST_CASE("unsigned long long fields of a structure are received, and so are the fields after them", "[structured-fields]")
{
    LOGMALLOCLIST sent;
    initLogMallocList(&sent);
    Unsigned64 in = {11, LARGE, {LARGE, 2, 3}, logged_values(&sent, 4), logged_values(&sent, 5), 22};

    USERDEFINEDTYPELIST types;
    initUserDefinedTypeList(&types);
    define(&types);
    Wire wire;
    REQUIRE(xdr_userdefinedtypelist(&wire.xdrs, &types, true));
    REQUIRE(run(&wire.xdrs, &sent, &types, &in, UDA_PROTOCOL_2_10, nullptr));
    freeUserDefinedTypeList(&types);
    freeMallocLogList(&sent);

    wire.rewind_for_decode();
    USERDEFINEDTYPELIST received_types;
    initUserDefinedTypeList(&received_types);
    REQUIRE(xdr_userdefinedtypelist(&wire.xdrs, &received_types, true));
    LOGMALLOCLIST received;
    initLogMallocList(&received);
    Unsigned64 out = {};
    NTREE* tree = nullptr;
    REQUIRE(run(&wire.xdrs, &received, &received_types, &out, UDA_PROTOCOL_2_10, &tree));

    CHECK(out.before == 11);
    CHECK(out.scalar == LARGE);
    CHECK(out.array[0] == LARGE);
    CHECK(out.array[2] == 3);
    REQUIRE(out.pointer != nullptr);
    CHECK(out.pointer[3] == LARGE + 3);
    REQUIRE(out.opaque != nullptr);
    CHECK(static_cast<unsigned long long*>(out.opaque)[4] == LARGE + 4);
    CHECK(out.after == 22);

    freeMallocLogList(&received);
    freeUserDefinedTypeList(&received_types);
}

// A macOS client before 2.10.1 does not read these fields, so a macOS sender must go on leaving them out for it
TEST_CASE("unsigned long long fields are sent to a peer of protocol 10 as earlier releases sent them", "[structured-fields]")
{
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    Unsigned64 in = {11, LARGE, {LARGE, 2, 3}, logged_values(&mallocs, 4), nullptr, 22};

    USERDEFINEDTYPELIST with, without;
    initUserDefinedTypeList(&with);
    initUserDefinedTypeList(&without);
    define(&with, true, false);
    define(&without, false, false);
    Wire all, some;
    REQUIRE(run(&all.xdrs, &mallocs, &with, &in, UDA_PROTOCOL_2_10 - 1, nullptr));
    REQUIRE(run(&some.xdrs, &mallocs, &without, &in, UDA_PROTOCOL_2_10 - 1, nullptr));
#ifdef __APPLE__
    CHECK(all.sent() == some.sent());
#else
    CHECK(all.sent().size() >= some.sent().size() + 8 * 8);
#endif
    freeUserDefinedTypeList(&with);
    freeUserDefinedTypeList(&without);
    freeMallocLogList(&mallocs);
}

// Types that are not transferred: the field is known not to have been received, and everything else is right

namespace {

struct Inner
{
    int value;
};

struct Untransferred
{
    int before;
    char bytes[32];    // the field of the case, by value
    void* pointer;     // the same type as a pointer
    Inner inner;
    int after;
};

struct Case
{
    const char* type;        // as the plugin names it
    int atomictype;
    const char* named;       // as the error names it
    const char* suggested;
};

const Case CASES[] = {
    {"long", UDA_TYPE_LONG, "type long.", "use long long"},
    {"int", UDA_TYPE_LONG, "type long.", "use long long"},    // the name udaNameType() gives
    {"unsigned long", UDA_TYPE_UNSIGNED_LONG, "type unsigned long.", "use unsigned long long"},
    {"COMPLEX", UDA_TYPE_COMPLEX, "type COMPLEX.", "float or double"},
    {"DCOMPLEX", UDA_TYPE_DCOMPLEX, "type DCOMPLEX.", "float or double"},
    {"UNDECLARED", UDA_TYPE_UNKNOWN, "type UNDECLARED.", "long long"},
    {"UNDECLARED", UDA_TYPE_ENUM, "type UNDECLARED.", "long long"},    // an atomic type that has no place in a structure
    {"UNDECLARED", UDA_TYPE_COMPOUND, "type UNDECLARED.", "long long"},
};

// A structure received over memory that was used before, with its tree
struct Received
{
    LOGMALLOCLIST sent, mallocs;
    USERDEFINEDTYPELIST types, received_types;
    Wire wire;
    void* data = nullptr;
    NTREE* tree = nullptr;
    Untransferred in = {};

    explicit Received(const Case& c, int count)
    {
        initLogMallocList(&sent);
        initLogMallocList(&mallocs);
        initUserDefinedTypeList(&types);
        initUserDefinedTypeList(&received_types);

        USERDEFINEDTYPE inner;
        initUserDefinedType(&inner);
        std::strcpy(inner.name, "INNER");
        inner.size = sizeof(Inner);
        addCompoundField(&inner, field("value", "int", UDA_TYPE_INT, 0, 1, sizeof(int), 0));
        addUserDefinedType(&types, inner);

        const bool declared = std::string(c.type) != "UNDECLARED";
        const int size = declared ? static_cast<int>(getsizeof(&types, c.type)) : 8;
        USERDEFINEDTYPE t;
        initUserDefinedType(&t);
        std::strcpy(t.name, "UNSIGNED64");
        t.size = sizeof(Untransferred);
        addCompoundField(&t, field("before", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(Untransferred, before)));
        addCompoundField(&t, field("absent", c.type, c.atomictype, 0, count, size, offsetof(Untransferred, bytes) + 4));
        if (declared) {
            addCompoundField(&t, field("absent_pointer", (std::string(c.type) + " *").c_str(), c.atomictype, 1, 1,
                                       sizeof(void*), offsetof(Untransferred, pointer)));
            in.pointer = malloc(64);
            std::memset(in.pointer, 1, 64);
            addMalloc(&sent, in.pointer, 2, size, c.type);
        }
        addCompoundField(&t, field("inner", "INNER", c.atomictype == UDA_TYPE_COMPOUND ? UDA_TYPE_COMPOUND : UDA_TYPE_UNKNOWN, 0, 1, sizeof(Inner), offsetof(Untransferred, inner)));
        addCompoundField(&t, field("after", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(Untransferred, after)));
        addUserDefinedType(&types, t);

        std::memset(in.bytes, 1, sizeof(in.bytes));
        in.before = 11;
        in.inner.value = 33;
        in.after = 22;
        REQUIRE(xdr_userdefinedtypelist(&wire.xdrs, &types, true));
        REQUIRE(run(&wire.xdrs, &sent, &types, &in, UDA_PROTOCOL_2_10, nullptr));
        wire.rewind_for_decode();
        REQUIRE(xdr_userdefinedtypelist(&wire.xdrs, &received_types, true));
        LOGSTRUCTLIST structs;
        initLogStructList(&structs);
        for (int i = 0; i < 50; ++i) {    // freed storage that is likely to be used again
            void* used = malloc(sizeof(Untransferred));
            std::memset(used, 0x5a, sizeof(Untransferred));
            free(used);
        }
        // Received as one structure in storage of the codec's own
        REQUIRE(xdrUserDefinedData(&wire.xdrs, &mallocs, &structs, &received_types,
                                   findUserDefinedType(&received_types, "UNSIGNED64", 0), &data, 1, 0, nullptr, 0, &tree,
                                   UDA_PROTOCOL_2_10, UDA_MALLOC_SOURCE_NONE));
        REQUIRE(tree != nullptr);
        std::strcpy(tree->name, "data");
        closeUdaError();
    }
    Received(const Received&) = delete;
    Received& operator=(const Received&) = delete;
    ~Received()
    {
        freeMallocLogList(&sent);
        freeMallocLogList(&mallocs);
        freeUserDefinedTypeList(&types);
        freeUserDefinedTypeList(&received_types);
        closeUdaError();
    }

    const int* get_int(const char* name) { return static_cast<int*>(getNodeStructureComponentData(&mallocs, tree, name)); }
};

std::string only_error()
{
    REQUIRE(udaNumErrors() == 1);
    auto errors = std::make_unique<UDA_ERROR_STACK>();
    concatUdaError(errors.get());
    closeUdaError();
    return errors->idamerror[0].msg;
}

} // namespace

TEST_CASE("a field of a type that is not transferred is an error to read, and the other fields are right", "[structured-fields]")
{
    const Case c = GENERATE(from_range(std::begin(CASES), std::end(CASES)));
    const int count = GENERATE(1, 2);
    INFO(c.type << " atomic type " << c.atomictype << " count " << count);
    Received r(c, c.atomictype == UDA_TYPE_DCOMPLEX ? 1 : count);

    // Not a word of what was in memory before
    for (const auto& f : std::vector<COMPOUNDFIELD>(r.tree->userdefinedtype->compoundfield,
                                                    r.tree->userdefinedtype->compoundfield + r.tree->userdefinedtype->fieldcount)) {
        if (std::string(f.name).rfind("absent", 0) != 0) continue;
        const int bytes = f.pointer ? static_cast<int>(sizeof(void*)) : f.count * f.size;
        for (int i = 0; i < bytes; ++i) CHECK(static_cast<char*>(r.data)[f.offset + i] == 0);
    }

    CHECK(getNodeStructureComponentData(&r.mallocs, r.tree, "absent") == nullptr);
    CHECK(getNodeStructureComponentData(&r.mallocs, r.tree, "absent") == nullptr);
    std::string message = only_error();    // one, though it was read twice
    CHECK(message.find("Field absent ") != std::string::npos);
    CHECK(message.find(c.named) != std::string::npos);
    CHECK(message.find("does not transfer this type in structures") != std::string::npos);
    CHECK(message.find(c.suggested) != std::string::npos);

    CHECK(getNodeStructureComponentData(&r.mallocs, r.tree, "data.absent") == nullptr);    // by its full name
    CHECK(only_error() == message);

    CHECK(castNodeStructureComponentDatatoFloat(&r.mallocs, r.tree, "absent") == nullptr);
    CHECK(castNodeStructureComponentDatatoDouble(&r.mallocs, r.tree, "absent") == nullptr);
    CHECK(castNodeStructureComponentDatatoShort(&r.mallocs, r.tree, "absent") == nullptr);
    CHECK(only_error() == message);
    float filled = 7;
    getNodeStructureComponentFloatData_f(&r.mallocs, r.tree, "absent", &filled);
    CHECK(filled == 7);
    CHECK(only_error() == message);

    if (std::string(c.type) != "UNDECLARED") {
        CHECK(getNodeStructureComponentData(&r.mallocs, r.tree, "absent_pointer") == nullptr);
        CHECK(only_error().find("Field absent_pointer ") != std::string::npos);
        CHECK(castNodeStructureComponentDatatoFloat(&r.mallocs, r.tree, "absent_pointer") == nullptr);
        CHECK(only_error().find("Field absent_pointer ") != std::string::npos);
    }

    REQUIRE(r.get_int("before") != nullptr);
    CHECK(*r.get_int("before") == 11);
    CHECK(*r.get_int("value") == 33);
    CHECK(r.get_int("inner") != nullptr);
    CHECK(*r.get_int("after") == 22);
    CHECK(r.get_int("not_a_field") == nullptr);    // as before: no such field is not an error
    CHECK(udaNumErrors() == 0);
    if (std::string(c.type) != "UNDECLARED") {
        printNodeStructure(&r.mallocs, r.tree);
        CHECK(udaNumErrors() == 0);
    }
}
