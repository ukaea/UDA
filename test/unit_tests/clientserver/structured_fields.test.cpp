// Which fields of a structure are sent and received: the real reply codec sends a definition and data with every field
// between two known ones, so a field that one side leaves out and the other expects shows in what follows it.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <clientserver/errorLog.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>
#include <structures/genStructs.h>
#include <structures/sizeUserDefinedData.h>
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

struct Wire
{
    std::vector<char> buf;
    XDR xdrs;
    Wire() : buf(64 * 1024, 0) { xdrmem_create(&xdrs, buf.data(), static_cast<u_int>(buf.size()), XDR_ENCODE); }
    ~Wire() { xdr_destroy(&xdrs); }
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

int run(XDR* xdrs, LOGMALLOCLIST* mallocs, USERDEFINEDTYPELIST* types, void* data, int protocol, NTREE** tree)
{
    LOGSTRUCTLIST structs;
    initLogStructList(&structs);
    return xdrUserDefinedData(xdrs, mallocs, &structs, types, findUserDefinedType(types, "UNSIGNED64", 0), &data, 0, 0,
                              nullptr, 0, tree, protocol, UDA_MALLOC_SOURCE_NONE);
}

} // namespace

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
    {"unsigned long", UDA_TYPE_UNSIGNED_LONG, "type unsigned long.", "use long long"},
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

// unsigned long long. On macOS a structure with such a field is refused, by who sends it and by who reads it: a sender on
// macOS leaves the field out and the reader is not told. On Linux it is sent and received.

namespace {

#ifdef __APPLE__
constexpr bool REFUSED = true;
#else
constexpr bool REFUSED = false;
#endif

constexpr unsigned long long LARGE = 0xFEDCBA9876543210ULL;

struct Held
{
    int number;
    unsigned long long value;
};

struct Holder
{
    int before;
    Held held;          // by value
    Held* pointer;      // to an array of two
    void* opaque;       // to unsigned long long
    unsigned long long own;
    unsigned long long* own_pointer;
    int after;
};

enum class Form { None, Scalar, Pointer, NullPointer, HeldByValue, PointerToHeld, NullPointerToHeld, Opaque, NoAtomicType };

struct Refusal
{
    LOGMALLOCLIST mallocs;
    USERDEFINEDTYPELIST types;
    Holder in = {};

    // `atomic` is the atomic type of the fields: with that of long long every platform sends what Linux sends
    explicit Refusal(Form form, int atomic = UDA_TYPE_UNSIGNED_LONG64)
    {
        initLogMallocList(&mallocs);
        initUserDefinedTypeList(&types);
        const std::string type = atomic == UDA_TYPE_LONG64 ? "long long" : "unsigned long long";

        USERDEFINEDTYPE held;
        initUserDefinedType(&held);
        std::strcpy(held.name, "HELD");
        held.size = sizeof(Held);
        addCompoundField(&held, field("number", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(Held, number)));
        addCompoundField(&held, field("value", type.c_str(), atomic, 0, 1, 8, offsetof(Held, value)));
        addUserDefinedType(&types, held);    // defined always, and used by some

        USERDEFINEDTYPE t;
        initUserDefinedType(&t);
        std::strcpy(t.name, "UNSIGNED64");
        t.size = sizeof(Holder);
        addCompoundField(&t, field("before", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(Holder, before)));
        in = {11, {1, LARGE}, nullptr, nullptr, LARGE, nullptr, 22};
        switch (form) {
            case Form::None:
                break;
            case Form::Scalar:
                addCompoundField(&t, field("own", type.c_str(), atomic, 0, 1, 8, offsetof(Holder, own)));
                break;
            case Form::NoAtomicType:
                addCompoundField(&t, field("own", type.c_str(), UDA_TYPE_UNKNOWN, 0, 1, 8, offsetof(Holder, own)));
                break;
            case Form::Pointer:
                in.own_pointer = static_cast<unsigned long long*>(calloc(2, 8));
                in.own_pointer[1] = LARGE;
                addMalloc(&mallocs, in.own_pointer, 2, 8, type.c_str());
                [[fallthrough]];
            case Form::NullPointer:
                addCompoundField(&t, field("own_pointer", (type + " *").c_str(), atomic, 1, 1, sizeof(void*),
                                           offsetof(Holder, own_pointer)));
                break;
            case Form::HeldByValue:
                addCompoundField(&t, field("held", "HELD", UDA_TYPE_UNKNOWN, 0, 1, sizeof(Held), offsetof(Holder, held)));
                break;
            case Form::PointerToHeld:
                in.pointer = static_cast<Held*>(calloc(2, sizeof(Held)));
                in.pointer[1].value = LARGE;
                addMalloc(&mallocs, in.pointer, 2, sizeof(Held), "HELD");
                [[fallthrough]];
            case Form::NullPointerToHeld:
                addCompoundField(&t, field("pointer", "HELD", UDA_TYPE_UNKNOWN, 1, 1, sizeof(void*), offsetof(Holder, pointer)));
                break;
            case Form::Opaque:
                in.opaque = calloc(2, 8);
                addMalloc(&mallocs, in.opaque, 2, 8, "unsigned long long");
                addCompoundField(&t, field("opaque", "void", UDA_TYPE_UNKNOWN, 1, 1, sizeof(void*), offsetof(Holder, opaque)));
                break;
        }
        addCompoundField(&t, field("after", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(Holder, after)));
        addUserDefinedType(&types, t);
    }
    Refusal(const Refusal&) = delete;
    Refusal& operator=(const Refusal&) = delete;
    ~Refusal()
    {
        freeMallocLogList(&mallocs);
        freeUserDefinedTypeList(&types);
        closeUdaError();
    }
};

// The fields of long long in a definition become unsigned long long
void make_unsigned(USERDEFINEDTYPELIST* types)
{
    for (int i = 0; i < types->listCount; ++i) {
        for (int j = 0; j < types->userdefinedtype[i].fieldcount; ++j) {
            COMPOUNDFIELD& f = types->userdefinedtype[i].compoundfield[j];
            if (f.atomictype == UDA_TYPE_LONG64) {
                f.atomictype = UDA_TYPE_UNSIGNED_LONG64;
                std::strcpy(f.type, f.pointer ? "unsigned long long *" : "unsigned long long");
            }
        }
    }
}

void check_refusal(const char* structure, const char* name)
{
    REQUIRE(udaNumErrors() >= 1);
    auto errors = std::make_unique<UDA_ERROR_STACK>();
    concatUdaError(errors.get());
    closeUdaError();
    CHECK(errors->idamerror[0].code == UDA_STRUCTURE_ERR_REFUSED);
    const std::string message = errors->idamerror[0].msg;
    INFO(message);
    CHECK(message.find(std::string("Structure ") + structure + " ") != std::string::npos);
    CHECK(message.find(std::string("field ") + name + " ") != std::string::npos);
    CHECK(message.find("Use long long") != std::string::npos);
    CHECK(message.find("client on Linux from a server on Linux") != std::string::npos);
}

struct Expected
{
    Form form;
    bool refused;    // on macOS
    const char* structure;
    const char* name;
};

const Expected FORMS[] = {
    {Form::None, false, "", ""},    // the definition of HELD is sent, and no data of it
    {Form::Scalar, true, "UNSIGNED64", "own"},
    {Form::NoAtomicType, true, "UNSIGNED64", "own"},
    {Form::Pointer, true, "UNSIGNED64", "own_pointer"},
    {Form::NullPointer, true, "UNSIGNED64", "own_pointer"},
    {Form::HeldByValue, true, "HELD", "value"},
    {Form::PointerToHeld, true, "HELD", "value"},
    {Form::NullPointerToHeld, false, "", ""},
    {Form::Opaque, true, "UNSIGNED64", "opaque"},
};

} // namespace

TEST_CASE("a sender on macOS refuses a structure with an unsigned long long field, before it sends any", "[structured-fields]")
{
    const Expected c = GENERATE(from_range(std::begin(FORMS), std::end(FORMS)));
    CAPTURE(static_cast<int>(c.form));
    Refusal r(c.form);
    const bool refused = REFUSED && c.refused;

    const USERDEFINEDTYPE* type = nullptr;
    const COMPOUNDFIELD* found = nullptr;
    CHECK(udaFindRefusedField(&r.mallocs, &r.types, findUserDefinedType(&r.types, "UNSIGNED64", 0), &r.in, 1, &type,
                              &found) == refused);
    if (refused) {
        REQUIRE(found != nullptr);
        CHECK(std::string(type->name) == c.structure);
        CHECK(std::string(found->name) == c.name);
    }

    // The codec refuses as well, for those who send without asking first
    Wire wire;
    CHECK((run(&wire.xdrs, &r.mallocs, &r.types, &r.in, UDA_PROTOCOL_2_10, nullptr) != 0) == !refused);
    if (refused) check_refusal(c.structure, c.name);
}

TEST_CASE("a reader on macOS refuses a structure with an unsigned long long field", "[structured-fields]")
{
    const Expected c = GENERATE(from_range(std::begin(FORMS), std::end(FORMS)));
    if (c.form == Form::NoAtomicType || (REFUSED && c.form == Form::Opaque)) return;    // cannot be sent here
    CAPTURE(static_cast<int>(c.form));
    Refusal r(c.form, UDA_TYPE_LONG64);
    Wire wire;
    REQUIRE(run(&wire.xdrs, &r.mallocs, &r.types, &r.in, UDA_PROTOCOL_2_10, nullptr));
    wire.rewind_for_decode();
    make_unsigned(&r.types);

    LOGMALLOCLIST received;
    initLogMallocList(&received);
    Holder out = {};
    NTREE* tree = nullptr;
    const bool refused = REFUSED && c.refused;
    CHECK((run(&wire.xdrs, &received, &r.types, &out, UDA_PROTOCOL_2_10, &tree) != 0) == !refused);
    if (refused) {
        check_refusal(c.structure, c.name);
    } else {
        CHECK(out.before == 11);
        CHECK(out.after == 22);
        if (c.form == Form::Scalar) CHECK(out.own == LARGE);
        if (c.form == Form::Pointer) CHECK(out.own_pointer[1] == LARGE);
        if (c.form == Form::HeldByValue) CHECK(out.held.value == LARGE);
        if (c.form == Form::PointerToHeld) CHECK(out.pointer[1].value == LARGE);
        CHECK(udaNumErrors() == 0);
    }
    freeMallocLogList(&received);

    // The next structure is read as before: the nesting level was restored
    Refusal next(Form::None);
    Wire again;
    REQUIRE(run(&again.xdrs, &next.mallocs, &next.types, &next.in, UDA_PROTOCOL_2_10, nullptr));
}

TEST_CASE("a pointer field with no data is null, whatever its type", "[structured-fields]")
{
    struct WithPointer
    {
        int before;
        void* pointer;
        int after;
    };
    const auto [type, atomic, logged] = GENERATE(table<const char*, int, bool>({{"int *", UDA_TYPE_INT, false},
                                                                                {"float *", UDA_TYPE_FLOAT, false},
                                                                                {"void", UDA_TYPE_UNKNOWN, false},
                                                                                {"UNDECLARED *", UDA_TYPE_UNKNOWN, true},
                                                                                {"UNDECLARED *", UDA_TYPE_ENUM, true}}));
    CAPTURE(type, atomic);
    LOGMALLOCLIST sent, received;
    initLogMallocList(&sent);
    initLogMallocList(&received);
    USERDEFINEDTYPELIST types;
    initUserDefinedTypeList(&types);
    USERDEFINEDTYPE t;
    initUserDefinedType(&t);
    std::strcpy(t.name, "UNSIGNED64");
    t.size = sizeof(WithPointer);
    addCompoundField(&t, field("before", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(WithPointer, before)));
    addCompoundField(&t, field("pointer", type, atomic, 1, 1, sizeof(void*), offsetof(WithPointer, pointer)));
    addCompoundField(&t, field("after", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(WithPointer, after)));
    addUserDefinedType(&types, t);
    WithPointer in = {11, nullptr, 22};
    if (logged) {
        in.pointer = calloc(2, 4);
        addMalloc(&sent, in.pointer, 2, 4, "UNDECLARED");
    }
    Wire wire;
    REQUIRE(run(&wire.xdrs, &sent, &types, &in, UDA_PROTOCOL_2_10, nullptr));
    wire.rewind_for_decode();
    WithPointer out = {};
    NTREE* tree = nullptr;
    REQUIRE(run(&wire.xdrs, &received, &types, &out, UDA_PROTOCOL_2_10, &tree));
    std::strcpy(tree->name, "data");

    CHECK(out.after == 22);
    CHECK(getNodeStructureComponentData(&received, tree, "pointer") == nullptr);
    CHECK(castNodeStructureComponentDatatoFloat(&received, tree, "pointer") == nullptr);
    CHECK(castNodeStructureComponentDatatoDouble(&received, tree, "pointer") == nullptr);
    CHECK(castNodeStructureComponentDatatoShort(&received, tree, "pointer") == nullptr);
    float filled = 7;
    getNodeStructureComponentFloatData_f(&received, tree, "pointer", &filled);
    CHECK(filled == 7);
    freeMallocLogList(&sent);
    freeMallocLogList(&received);
    freeUserDefinedTypeList(&types);
    closeUdaError();
}

TEST_CASE("a malloc log is searched without the position of a released handle", "[structured_fields]")
{
    LOGMALLOCLIST log;
    initLogMallocList(&log);
    void* first = calloc(1, 4);
    void* second = calloc(1, 4);
    addMalloc(&log, first, 1, 4, "int");
    addMalloc(&log, second, 1, 4, "int");
    int count = 0;
    int size = 0;
    const char* type = nullptr;

    unsigned int position = 0;
    unsigned int other = 0;
    setLastMallocIndexValue(&position);
    releaseLastMallocIndexValue(&other);    // not the one in use
    findMalloc(&log, &second, &count, &size, &type);
    CHECK(count == 1);
    CHECK(position == 1);

    releaseLastMallocIndexValue(&position);
    findMalloc(&log, &first, &count, &size, &type);
    CHECK(count == 1);
    CHECK(position == 1);
    freeMallocLogList(&log);
}

TEST_CASE("the member that is read decides whether its type is transferred", "[structured-fields]")
{
    int values[3] = {1, 2, 3};
    USERDEFINEDTYPE t;
    initUserDefinedType(&t);
    std::strcpy(t.name, "REPEATED");
    t.size = sizeof(values);
    addCompoundField(&t, field("twice", "UNDECLARED", UDA_TYPE_UNKNOWN, 0, 1, sizeof(int), 0));
    addCompoundField(&t, field("twice", "int", UDA_TYPE_INT, 0, 1, sizeof(int), sizeof(int)));
    addCompoundField(&t, field("node", "long", UDA_TYPE_LONG, 0, 1, sizeof(int), 2 * sizeof(int)));    // named as its structure
    NTREE node;
    initNTree(&node);
    std::strcpy(node.name, "node");
    node.userdefinedtype = &t;
    node.data = values;
    LOGMALLOCLIST mallocs;
    initLogMallocList(&mallocs);
    closeUdaError();

    CHECK(getNodeStructureComponentData(&mallocs, &node, "twice") == &values[1]);
    CHECK(udaNumErrors() == 0);
    CHECK(getNodeStructureComponentData(&mallocs, &node, "node") == nullptr);
    CHECK(only_error().find("Field node ") != std::string::npos);

    freeMallocLogList(&mallocs);
    freeUserDefinedType(&t);
}
