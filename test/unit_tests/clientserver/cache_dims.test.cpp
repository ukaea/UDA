// A cache entry stores dimensions expanded, never as compression models, whatever protocol version it is written at
// and whether compression was requested: the next reader may be an older release (uda-8xg.68).
#include <catch2/catch_test_macros.hpp>

#include <cache/cache.h>
#include <clientserver/compressDimInternal.h>
#include <clientserver/initStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

std::vector<char> slurp(FILE* fp)
{
    std::fflush(fp);
    std::rewind(fp);
    std::vector<char> bytes;
    char buffer[4096];
    size_t got;
    while ((got = std::fread(buffer, 1, sizeof(buffer), fp)) > 0) {
        bytes.insert(bytes.end(), buffer, buffer + got);
    }
    return bytes;
}

// What protocol2 writes for the block as it is (the dimensions prepared for the protocol version)
std::vector<char> sent(DATA_BLOCK* block, int protocol)
{
    FILE* fp = std::tmpfile();
    REQUIRE(fp != nullptr);
    XDR xdrs;
    xdrstdio_create(&xdrs, fp, XDR_ENCODE);
    DATA_BLOCK_LIST list{};
    list.count = 1;
    list.data = block;
    int token;
    REQUIRE(protocol2(&xdrs, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, &token, nullptr, nullptr, &list, protocol, nullptr, 0,
                      0) == 0);
    xdr_destroy(&xdrs);
    auto bytes = slurp(fp);
    std::fclose(fp);
    return bytes;
}

std::vector<char> cached(const DATA_BLOCK* block, int protocol)
{
    FILE* fp = std::tmpfile();
    REQUIRE(fp != nullptr);
    writeCacheData(fp, nullptr, nullptr, block, protocol, nullptr, 0, 0);
    auto bytes = slurp(fp);
    std::fclose(fp);
    return bytes;
}

// A one-dimensional block of 200 doubles on a regular axis, with a compression model on it when asked
struct Block {
    DATA_BLOCK block{};
    std::vector<double> data = std::vector<double>(200, 1.5);
    std::vector<double> axis = std::vector<double>(200);
    std::vector<int> sams;
    std::vector<double> offs;
    std::vector<double> ints;

    explicit Block(int plugin_method = -1)
    {
        for (size_t i = 0; i < axis.size(); ++i) {
            axis[i] = 0.5 * static_cast<double>(i);
        }
        initDataBlock(&block);
        block.data_type = UDA_TYPE_DOUBLE;
        block.data_n = static_cast<int>(data.size());
        block.data = reinterpret_cast<char*>(data.data());
        block.rank = 1;
        block.order = -1;
        block.dims = static_cast<DIMS*>(std::calloc(1, sizeof(DIMS)));
        initDimBlock(&block.dims[0]);
        block.dims[0].data_type = UDA_TYPE_DOUBLE;
        block.dims[0].dim_n = static_cast<int>(axis.size());
        block.dims[0].dim = reinterpret_cast<char*>(axis.data());
        block.dims[0].dim0 = 0.0;
        block.dims[0].diff = 0.5;
        if (plugin_method >= 0) {
            // As a plugin supplies it: the model, and the array too
            block.dims[0].compressed = 1;
            block.dims[0].method = plugin_method;
            if (plugin_method == 1) {           // two domains of 100 values
                sams = {100, 100};
                offs = {0.0, 50.0};
                ints = {0.5, 0.5};
                block.dims[0].udoms = 2;
            } else if (plugin_method == 3) {    // a single domain
                offs = {0.0};
                ints = {0.5};
                block.dims[0].udoms = static_cast<unsigned int>(axis.size());
            }
            block.dims[0].sams = sams.empty() ? nullptr : sams.data();
            block.dims[0].offs = offs.empty() ? nullptr : reinterpret_cast<char*>(offs.data());
            block.dims[0].ints = ints.empty() ? nullptr : reinterpret_cast<char*>(ints.data());
        }
        block.client_block.compressDim = 1;     // the client asked for compression
    }
    ~Block() { std::free(block.dims); }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;
};

} // namespace

TEST_CASE("A cache entry holds dimensions expanded, at any protocol version", "[cache][compressDim]")
{
    for (int protocol : {8, 10, 11}) {
        // -1: a plain axis the sender compresses itself; else the method of a model a plugin supplied
        for (int plugin_method : {-1, static_cast<int>(UDA_DIM_METHOD_LINEAR), 1, 3, static_cast<int>(UDA_DIM_METHOD_LINEAR_FMA)}) {
            INFO("protocol " << protocol << ", plugin method " << plugin_method);
            const bool plugin_model = plugin_method >= 0;
            Block block(plugin_method);

            // The reference: the same block sent with compression off, so dimensions as plain arrays
            Block reference;
            reference.block.client_block.compressDim = 0;
            const auto expanded = sent(&reference.block, protocol);

            // Sent as a reply to a client that asked for compression, it is smaller: the check is not vacuous
            const auto compressed_on_wire = sent(&block.block, protocol);
            // (not for method 4 to a peer that cannot decode it: that is expanded for it)
            if (plugin_method != UDA_DIM_METHOD_LINEAR_FMA || protocol >= 11) {
                REQUIRE(compressed_on_wire.size() < expanded.size());
            }

            const auto entry = cached(&block.block, protocol);
            REQUIRE(entry.size() == expanded.size());
            REQUIRE((entry == expanded) == true);

            // and the caller's block is as it was
            REQUIRE(block.block.dims[0].compressed == (plugin_model ? 1 : 0));
            REQUIRE(block.block.dims[0].dim == reinterpret_cast<char*>(block.axis.data()));
            REQUIRE(block.block.client_block.compressDim == 1);
        }
    }
}

TEST_CASE("A block with an invalid compression model is not cached as a model", "[cache][compressDim]")
{
    for (int protocol : {8, 10, 11}) {
        INFO("protocol " << protocol);
        Block block(1);
        block.sams = {100, 50};         // 150 values for a 200 element axis
        block.block.dims[0].sams = block.sams.data();
        const auto entry = cached(&block.block, protocol);

        // The model cannot be sent (protocol2 refuses the block), so the entry is cut short, never a model plus a
        // complete record: it is shorter than the same block with a valid model expanded
        Block reference;
        reference.block.client_block.compressDim = 0;
        CHECK(entry.size() < sent(&reference.block, protocol).size());

        FILE* fp = std::tmpfile();
        REQUIRE(fp != nullptr);
        std::fwrite(entry.data(), 1, entry.size(), fp);
        std::rewind(fp);
        DATA_BLOCK* read = readCacheData(fp, nullptr, nullptr, protocol, nullptr, 0, 0);
        if (read != nullptr) {
            for (unsigned int i = 0; i < read->rank; ++i) {
                CHECK(read->dims[i].compressed == 0);
            }
            freeDataBlock(read);
            std::free(read);
        }
        std::fclose(fp);
    }
}

// The entry is read by this release, or a newer one, whatever version it is written at: a negative native long keeps its
// type, as it does when the reply is not cached
TEST_CASE("A cache entry keeps the type of a negative native long dimension", "[cache]")
{
    for (int protocol : {8, 10, 11}) {
        INFO("protocol " << protocol);
        Block block;
        std::vector<long> axis(block.data.size(), 7);
        axis[1] = -5;
        block.block.dims[0].data_type = UDA_TYPE_LONG;
        block.block.dims[0].dim = reinterpret_cast<char*>(axis.data());
        const auto entry = cached(&block.block, protocol);
        FILE* fp = std::tmpfile();
        REQUIRE(fp != nullptr);
        std::fwrite(entry.data(), 1, entry.size(), fp);
        std::rewind(fp);
        DATA_BLOCK* read = readCacheData(fp, nullptr, nullptr, protocol, nullptr, 0, 0);
        std::fclose(fp);
        REQUIRE(read != nullptr);
        REQUIRE(read->rank == 1);
        CHECK(read->dims[0].data_type == UDA_TYPE_LONG);
        CHECK(reinterpret_cast<const long*>(read->dims[0].dim)[1] == -5);
        freeDataBlock(read);
        std::free(read);
    }
}
