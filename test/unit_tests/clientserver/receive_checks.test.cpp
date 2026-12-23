// The counts, sizes and text received from a peer are checked before they are used to allocate, index or read. Each
// message is written by the real encoders and has to be received as it is; with a value that no peer sends it has to be
// refused, and what was received so far has to be left in a state that can be freed.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/protocolXML2Put.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>
#include <structures/genStructs.h>
#include <structures/struct.h>
#include <structures/xdrUserDefinedData.h>

#include <climits>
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
