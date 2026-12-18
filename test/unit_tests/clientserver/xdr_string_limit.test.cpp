// A string received into a fixed array of N bytes must not be stored past it: xdr_string accepts up to the maximum it is
// given and then writes a terminator after them. The fields of the request and reply blocks (xdrlib.cpp) decode with a
// limit one under the array size; the strings of structured data are stored within their array, and one that fills
// it with no terminator is still transferred.
#include <catch2/catch_test_macros.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/xdrlib.h>
#include <structures/genStructs.h>
#include <structures/struct.h>
#include <structures/xdrUserDefinedData.h>
#include <clientserver/protocolXML2Put.h>
#include <catch2/generators/catch_generators.hpp>

#include <arpa/inet.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
#include <memory>
#include <string>
#include <vector>

// The largest single request made through operator new while a test watches (see the test of a very large count).
// It sees C++ allocation only, which is the form a regression to a scratch buffer sized from the count would take
namespace {
std::atomic<size_t> largest_new{0};
}

void* operator new(size_t size)
{
    size_t seen = largest_new.load();
    while (size > seen && !largest_new.compare_exchange_weak(seen, size)) {}
    if (void* memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, size_t) noexcept { std::free(memory); }

namespace {

constexpr int V11 = 11;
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

TEST_CASE("a request path is refused at STRING_LENGTH characters and kept at one fewer", "[xdr-string]")
{
    // Written field by field as xdr_request_data reads them (protocol 11), with no limit on the sender
    auto encode_request = [](Wire& wire, const std::string& path) {
        int request = 0, exp_number = 0, pass = 0, put = 0;
        REQUIRE(xdr_int(&wire.xdrs, &request));
        REQUIRE(xdr_int(&wire.xdrs, &exp_number));
        REQUIRE(xdr_int(&wire.xdrs, &pass));
        for (const std::string& text : {std::string("tpass"), std::string("archive"), std::string("device"), std::string("server")}) {
            send(wire, text);
        }
        send(wire, path);
        for (const std::string& text : {std::string("file"), std::string("format"), std::string("signal"), std::string("source"),
                                        std::string("/")}) {
            send(wire, text);
        }
        REQUIRE(xdr_int(&wire.xdrs, &put));
    };

    auto decode = [&](const std::string& path, REQUEST_DATA* request) {
        Wire wire(XDR_ENCODE);
        encode_request(wire, path);
        wire.rewind_for_decode();
        initRequestData(request);
        return xdr_request_data(&wire.xdrs, request, V11) != 0;
    };

    REQUEST_DATA request;
    const std::string longest(STRING_LENGTH - 1, 'p');
    REQUIRE(decode(longest, &request));
    CHECK(std::string(request.path) == longest);
    CHECK(std::string(request.file) == "file");   // the next field is intact

    CHECK_FALSE(decode(std::string(STRING_LENGTH, 'p'), &request));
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

// The structured data is sent and received by xdrUserDefinedData (replies) and xdrUserDefinedDataPut (a put from a client)
using Codec = decltype(&xdrUserDefinedData);
Codec codec = xdrUserDefinedData;
#define EACH_CODEC() codec = GENERATE(as<Codec>{}, xdrUserDefinedData, xdrUserDefinedDataPut)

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
    return codec(&wire.xdrs, &mallocs, &structs, &types, &as.type, &pointer, 0, 0, nullptr, 0, &tree, 7,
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
    const int rc = codec(&wire.xdrs, &mallocs, &structs, &types, &as.type, &pointer, 0, 0, nullptr, 0,
                                      &tree, 7, UDA_MALLOC_SOURCE_NONE);
    freeMallocLogList(&mallocs);
    return rc;
}

} // namespace

TEST_CASE("a string in a fixed array of a structure is stored within the array", "[xdr-string]")
{
    EACH_CODEC();
    // The array holds `size` bytes. A string that fills it with no terminator (as strncpy leaves it) is stored as it is, with
    // nothing written after it. A longer one, which only a sender with a larger array can send, is refused
    const int size = 16;
    StringStruct small(size, 1), large(2 * size, 1);
    for (const size_t length : {size_t{0}, size_t{size - 1}, size_t{size}, size_t{size + 1}}) {
        INFO("length " << length);
        std::vector<char> from(2 * size, 0);
        std::memset(from.data(), 'a', length);
        Wire wire(XDR_ENCODE);
        REQUIRE(send_structure(wire, large, from.data()));

        std::vector<char> to(size + 8, 'x');    // the last 8 bytes are not part of the structure
        const int rc = receive_structure(wire, small, to);
        CHECK(std::string(to.begin() + size, to.end()) == std::string(8, 'x'));
        if (length <= size) {
            CHECK(rc);
            CHECK(std::string(to.begin(), to.begin() + length) == std::string(length, 'a'));
        } else {
            CHECK_FALSE(rc);
        }
    }
}

TEST_CASE("a short string received against a definition with a very large count costs nothing like that count", "[xdr-string]")
{
    // The definition of the receiving structure comes from the sender. The storage taken follows the string on the wire:
    // a count of 1 GiB would not be a thing to allocate here (nor to zero), and the string is stored whole
    EACH_CODEC();
    const int size = 16;
    StringStruct sender(size, 1), receiver(1 << 30, 1);
    std::vector<char> from(size, 0);
    std::memcpy(from.data(), "hello", 5);
    Wire wire(XDR_ENCODE);
    REQUIRE(send_structure(wire, sender, from.data()));

    std::vector<char> to(size + 8, 'x');    // the definition says 1 GiB, the buffer is not
    largest_new = 0;
    CHECK(receive_structure(wire, receiver, to));
    CHECK(largest_new.load() < (1u << 20));
    CHECK(std::string(to.data()) == "hello");
    CHECK(std::string(to.begin() + 6, to.end()) == std::string(size + 2, 'x'));
}

TEST_CASE("a fixed-array string cut short on the wire is refused and its storage released (under a leak checker)", "[xdr-string]")
{
    // The length arrives and passes the limit, the bytes do not: the library has allocated for them by then. A leak check
    // (leaks --atExit on macOS, LeakSanitizer elsewhere) sees it if the storage is not released
    Wire wire(XDR_ENCODE);
    send(wire, std::string(200, 's'));
    xdr_destroy(&wire.xdrs);
    xdrmem_create(&wire.xdrs, wire.buf.data(), 4 + 8, XDR_DECODE);    // the length word and a few bytes of the string
    char field[300];
    std::memset(field, 'x', sizeof(field));
    CHECK_FALSE(WrapXDRCharRow(&wire.xdrs, field, sizeof(field), 250));
    CHECK(wire.xdrs.x_op == XDR_DECODE);
}

TEST_CASE("rows of a fixed two dimensional array filling their width round trip", "[xdr-string]")
{
    EACH_CODEC();
    // char s[3][8] with no terminators: what a sender using strncpy leaves. The same definition sends and receives
    const int stride = 8, rows = 3;
    StringStruct same(stride, rows);
    std::vector<char> from(stride * rows + 1, 0);    // the byte after the last row ends the last string
    for (int row = 0; row < rows; ++row) std::memset(&from[row * stride], 'a' + row, stride);
    Wire wire(XDR_ENCODE);
    REQUIRE(send_structure(wire, same, from.data()));

    std::vector<char> to(stride * rows + 8, 'x');
    CHECK(receive_structure(wire, same, to));
    CHECK(std::string(to.begin(), to.begin() + stride * rows) == std::string(from.begin(), from.end() - 1));
    CHECK(std::string(to.begin() + stride * rows, to.end()) == std::string(8, 'x'));
}

TEST_CASE("strings in a fixed two dimensional array are stored within their row", "[xdr-string]")
{
    EACH_CODEC();
    const int stride = 8, rows = 3;
    StringStruct small(stride, rows), large(4 * stride, rows);
    for (const size_t length : {size_t{stride - 1}, size_t{stride}, size_t{stride * rows}}) {
        INFO("length " << length);
        std::vector<char> from(4 * stride * rows, 0);
        for (int row = 0; row < rows; ++row) {
            std::memset(&from[row * 4 * stride], 'a' + row, length);
        }
        Wire wire(XDR_ENCODE);
        REQUIRE(send_structure(wire, large, from.data()));

        std::vector<char> to(stride * rows + 8, 'x');
        CHECK(receive_structure(wire, small, to));
        CHECK(std::string(to.begin() + stride * rows, to.end()) == std::string(8, 'x'));
        for (int row = 0; row < rows; ++row) {
            const size_t kept = std::min<size_t>(length, stride);
            CHECK(std::string(&to[row * stride], kept) == std::string(kept, 'a' + row));
        }
    }
}

TEST_CASE("a negative length for an allocated string is refused", "[xdr-string]")
{
    EACH_CODEC();
    // A pointer to a string (rank 0): the wire carries the count of the allocation, then the string
    USERDEFINEDTYPE type;
    initUserDefinedType(&type);
    std::strcpy(type.name, "PS");
    COMPOUNDFIELD field;
    initCompoundField(&field);
    std::strcpy(field.name, "s");
    std::strcpy(field.type, "STRING");
    field.atomictype = UDA_TYPE_STRING;
    field.pointer = 1;
    field.count = 1;
    field.size = sizeof(char*);
    addCompoundField(&type, field);
    type.size = sizeof(char*);

    struct Holder { char* s; } in;
    in.s = static_cast<char*>(malloc(6));
    std::strcpy(in.s, "hello");
    LOGMALLOCLIST mallocs;
    LOGSTRUCTLIST structs;
    USERDEFINEDTYPELIST types;
    initLogMallocList(&mallocs);
    initLogStructList(&structs);
    initUserDefinedTypeList(&types);
    addMalloc(&mallocs, in.s, 1, 6, "STRING");
    NTREE* tree = nullptr;
    Wire wire(XDR_ENCODE);
    void* pointer = &in;
    REQUIRE(codec(&wire.xdrs, &mallocs, &structs, &types, &type, &pointer, 0, 0, nullptr, 0, &tree, 7,
                               UDA_MALLOC_SOURCE_NONE));
    const auto end = static_cast<size_t>(xdr_getpos(&wire.xdrs));

    // the count of 6 sits just before the string length of 5
    auto word = [&](size_t at) { return static_cast<int>(ntohl(*reinterpret_cast<uint32_t*>(&wire.buf[at]))); };
    size_t at = 0;
    while (at + 8 <= end && !(word(at) == 6 && word(at + 4) == 5)) at += 4;
    REQUIRE(at + 8 <= end);

    for (const int count : {-1, -2, 6}) {
        INFO("count " << count);
        *reinterpret_cast<uint32_t*>(&wire.buf[at]) = htonl(static_cast<uint32_t>(count));
        Holder out = {nullptr};
        void* target = &out;
        LOGMALLOCLIST received;
        initLogMallocList(&received);
        NTREE* out_tree = nullptr;
        wire.rewind_for_decode();
        const int rc = codec(&wire.xdrs, &received, &structs, &types, &type, &target, 0, 0, nullptr, 0,
                                          &out_tree, 7, UDA_MALLOC_SOURCE_NONE);
        if (count < 0) {
            CHECK_FALSE(rc);
        } else {
            CHECK(rc);
            REQUIRE(out.s != nullptr);
            CHECK(std::string(out.s) == "hello");
        }
        freeMallocLogList(&received);
        xdr_setpos(&wire.xdrs, 0);
    }
    freeMallocLogList(&mallocs);    // frees in.s, which it holds
    free(type.compoundfield);
}
