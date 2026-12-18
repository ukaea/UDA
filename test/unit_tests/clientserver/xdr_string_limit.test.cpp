// A string field the receiver decodes into a fixed array of N bytes can hold N-1 characters: xdr_string accepts up to
// the maximum it is given and then writes a terminator after them. WrapXDRString(xdrs, field, N) is called with the
// array's size, so a string of exactly N characters must be refused, not stored one byte past the array.
#include <catch2/catch_test_macros.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/udaDefines.h>
#include <clientserver/xdrlib.h>
#include <structures/struct.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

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
