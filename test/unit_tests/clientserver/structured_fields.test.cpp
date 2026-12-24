// Which fields of a structure are sent and received: the real reply codec sends a definition and data with every field
// between two known ones, so a field that one side leaves out and the other expects shows in what follows it.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/udaDefines.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>
#include <structures/genStructs.h>
#include <structures/struct.h>
#include <structures/xdrUserDefinedData.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>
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
