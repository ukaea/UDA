// A string field the receiver decodes into a fixed array of N bytes can hold N-1 characters: xdr_string accepts up to
// the maximum it is given and then writes a terminator after them. WrapXDRString(xdrs, field, N) is called with the
// array's size, so a string of exactly N characters must be refused, not stored one byte past the array.
#include <catch2/catch_test_macros.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/xdrlib.h>
#include <structures/genStructs.h>
#include <structures/struct.h>
#include <structures/xdrUserDefinedData.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr size_t WIRE_SIZE = 64 * 1024;

struct Wire {
    std::vector<char> buf;
    XDR xdrs;
    explicit Wire(enum xdr_op op) : buf(WIRE_SIZE, 0)
    {
        xdrmem_create(&xdrs, buf.data(), static_cast<u_int>(buf.size()), op);
    }
    ~Wire() { xdr_destroy(&xdrs); }
    void rewind_for_decode()
    {
        xdr_setpos(&xdrs, 0);
        xdrs.x_op = XDR_DECODE;
    }
};

// A sender with no limit of its own: what a peer that is not this library's client can put on the wire
void send(Wire& wire, const std::string& text)
{
    REQUIRE(WrapXDRString(&wire.xdrs, text.c_str(), 100000));
}

// The field is STRING_LENGTH bytes, followed by a byte that must not change: xdr_string is in the C library, which a
// sanitizer does not instrument, so a write past the field is seen as a change to that byte
constexpr char CANARY = 'C';

bool receive(Wire& wire, std::unique_ptr<char[]>& field)
{
    field.reset(new char[STRING_LENGTH + 1]);
    std::memset(field.get(), 'x', STRING_LENGTH);
    field[STRING_LENGTH] = CANARY;
    wire.rewind_for_decode();
    const bool accepted = WrapXDRFixedString(&wire.xdrs, field.get(), STRING_LENGTH) != 0;
    CHECK(field[STRING_LENGTH] == CANARY);
    return accepted;
}

} // namespace

TEST_CASE("a string fills a field of STRING_LENGTH bytes up to its terminator", "[xdr-string]")
{
    std::unique_ptr<char[]> field;
    for (const size_t length : {size_t{0}, size_t{1}, size_t{STRING_LENGTH - 2}, size_t{STRING_LENGTH - 1}}) {
        INFO("length " << length);
        Wire wire(XDR_ENCODE);
        send(wire, std::string(length, 'a'));
        REQUIRE(receive(wire, field));
        CHECK(std::string(field.get()) == std::string(length, 'a'));
    }
}

TEST_CASE("a string as long as the field is refused, not stored past it", "[xdr-string]")
{
    std::unique_ptr<char[]> field;
    for (const size_t length : {size_t{STRING_LENGTH}, size_t{STRING_LENGTH + 1}, size_t{STRING_LENGTH + 7}, size_t{4000}}) {
        INFO("length " << length);
        Wire wire(XDR_ENCODE);
        send(wire, std::string(length, 'a'));
        CHECK_FALSE(receive(wire, field));
    }
}

TEST_CASE("a compound field whose name, type and description fill their arrays less the terminator round-trips", "[xdr-string]")
{
    // These travel with a limit one under the array size already (MAXELEMENTNAME - 1 characters stored): 255 characters
    // is what defineField() produces for a long description, and must still decode
    for (const size_t length : {size_t{254}, size_t{MAXELEMENTNAME - 1}}) {
        INFO("length " << length);
        COMPOUNDFIELD in = {};
        in.rank = 1;
        in.count = 1;
        std::memset(in.type, 't', length);
        std::memset(in.name, 'n', length);
        std::memset(in.desc, 'd', length);
        Wire wire(XDR_ENCODE);
        REQUIRE(xdr_compoundfield(&wire.xdrs, &in));
        wire.rewind_for_decode();
        COMPOUNDFIELD out = {};
        REQUIRE(xdr_compoundfield(&wire.xdrs, &out));
        CHECK(std::string(out.desc) == std::string(in.desc));
        CHECK(std::string(out.name) == std::string(in.name));
        CHECK(std::string(out.type) == std::string(in.type));
        free(out.shape);
    }
}

namespace {

// A structure of one fixed array of characters, as the structured-data protocol describes it: a single string of `size`
// bytes (rank 1, count = size), or strings of `stride` bytes laid end to end (rank 2, shape {stride, n}, count = total)
struct StringStruct
{
    USERDEFINEDTYPE type;
    explicit StringStruct(int stride, int n)
    {
        initUserDefinedType(&type);
        std::strcpy(type.name, "STRINGS");
        COMPOUNDFIELD field;
        initCompoundField(&field);
        std::strcpy(field.name, "s");
        std::strcpy(field.type, "STRING");
        field.atomictype = UDA_TYPE_STRING;
        field.rank = n > 1 ? 2 : 1;
        field.count = stride * n;
        field.shape = static_cast<int*>(malloc(field.rank * sizeof(int)));
        field.shape[0] = stride;
        if (n > 1) field.shape[1] = n;
        field.size = field.count;
        type.size = field.size;
        addCompoundField(&type, field);
    }
    ~StringStruct()
    {
        free(type.compoundfield[0].shape);
        free(type.compoundfield);
    }
};

int send_structure(Wire& wire, StringStruct& as, char* data)
{
    LOGMALLOCLIST mallocs;
    LOGSTRUCTLIST structs;
    USERDEFINEDTYPELIST types;
    initLogMallocList(&mallocs);
    initLogStructList(&structs);
    initUserDefinedTypeList(&types);
    NTREE* tree = nullptr;
    void* pointer = data;
    return xdrUserDefinedData(&wire.xdrs, &mallocs, &structs, &types, &as.type, &pointer, 0, 0, nullptr, 0, &tree, 7,
                              UDA_MALLOC_SOURCE_NONE);
}

// The receiving structure has `slack` bytes after it, which a write past its end would change
int receive_structure(Wire& wire, StringStruct& as, std::vector<char>& data)
{
    LOGMALLOCLIST mallocs;
    LOGSTRUCTLIST structs;
    USERDEFINEDTYPELIST types;
    initLogMallocList(&mallocs);
    initLogStructList(&structs);
    initUserDefinedTypeList(&types);
    NTREE* tree = nullptr;
    void* pointer = data.data();
    wire.rewind_for_decode();
    const int rc = xdrUserDefinedData(&wire.xdrs, &mallocs, &structs, &types, &as.type, &pointer, 0, 0, nullptr, 0,
                                      &tree, 7, UDA_MALLOC_SOURCE_NONE);
    freeMallocLogList(&mallocs);
    return rc;
}

} // namespace

TEST_CASE("a string in a fixed array of a structure fills it less the terminator, and no more", "[xdr-string]")
{
    // The longest string a 16 byte array holds is 15 characters. A sender with a larger array can send 16, which the
    // receiver must refuse and not store past its array
    const int size = 16;
    StringStruct small(size, 1), large(2 * size, 1);
    for (const size_t length : {size_t{0}, size_t{size - 1}, size_t{size}}) {
        INFO("length " << length);
        std::vector<char> from(2 * size, 0);
        std::memset(from.data(), 'a', length);
        Wire wire(XDR_ENCODE);
        REQUIRE(send_structure(wire, large, from.data()));

        std::vector<char> to(size + 8, 'x');    // the last 8 bytes are not part of the structure
        const int rc = receive_structure(wire, small, to);
        CHECK(std::string(to.begin() + size, to.end()) == std::string(8, 'x'));
        if (length < size) {
            CHECK(rc);
            CHECK(std::string(to.data()) == std::string(length, 'a'));
        } else {
            CHECK_FALSE(rc);
        }
    }
}

TEST_CASE("strings in a fixed two dimensional array are held to the length of one row", "[xdr-string]")
{
    const int stride = 8, rows = 3;
    StringStruct small(stride, rows), large(4 * stride, rows);
    for (const size_t length : {size_t{stride - 1}, size_t{stride}, size_t{3 * stride}}) {
        INFO("length " << length);
        std::vector<char> from(4 * stride * rows, 0);
        for (int row = 0; row < rows; ++row) {
            std::memset(&from[row * 4 * stride], 'a' + row, length);
        }
        Wire wire(XDR_ENCODE);
        REQUIRE(send_structure(wire, large, from.data()));

        std::vector<char> to(stride * rows + 8, 'x');
        const int rc = receive_structure(wire, small, to);
        CHECK(std::string(to.begin() + stride * rows, to.end()) == std::string(8, 'x'));
        if (length < stride) {
            CHECK(rc);
            for (int row = 0; row < rows; ++row) {
                CHECK(std::string(&to[row * stride]) == std::string(length, 'a' + row));
            }
        } else {
            CHECK_FALSE(rc);
        }
    }
}
