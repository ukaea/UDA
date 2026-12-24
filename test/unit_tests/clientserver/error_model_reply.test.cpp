// The error model of a received reply is validated, for the signal and for its dimensions. A reply is sent through the
// ordinary encoder over an in-memory record stream, its parameter count is changed in the encoded bytes, and it is
// received through the ordinary decoders: protocol2, and protocol, which the older protocol versions use.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <clientserver/errorParams.h>
#include <clientserver/initStructs.h>
#include <clientserver/protocol.h>
#include <clientserver/udaDefines.h>
#include <clientserver/udaErrors.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <clientserver/xdrlib.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

struct Pipe {
    std::vector<char> bytes;
    size_t rd = 0;
};

int pipe_write(void* h, void* buf, int n)
{
    auto* p = static_cast<Pipe*>(h);
    p->bytes.insert(p->bytes.end(), static_cast<char*>(buf), static_cast<char*>(buf) + n);
    return n;
}

int pipe_read(void* h, void* buf, int n)
{
    auto* p = static_cast<Pipe*>(h);
    const size_t k = (std::min)(p->bytes.size() - p->rd, static_cast<size_t>(n));
    if (k == 0) return -1;
    memcpy(buf, p->bytes.data() + p->rd, k);
    p->rd += k;
    return static_cast<int>(k);
}

// The buffers hold the whole reply, so that it is one fragment and its fields are contiguous
void make_stream(XDR* x, Pipe* p, enum xdr_op op)
{
    constexpr u_int size = 1 << 16;
#if defined(__APPLE__) || defined(__TIRPC__)
    xdrrec_create(x, size, size, reinterpret_cast<char*>(p), reinterpret_cast<int (*)(void*, void*, int)>(pipe_read),
                  reinterpret_cast<int (*)(void*, void*, int)>(pipe_write));
#else
    xdrrec_create(x, size, size, reinterpret_cast<char*>(p), reinterpret_cast<int (*)(char*, char*, int)>(pipe_read),
                  reinterpret_cast<int (*)(char*, char*, int)>(pipe_write));
#endif
    x->x_op = op;
}

std::vector<char> big_endian(const std::vector<int>& values)
{
    std::vector<char> out;
    for (int value : values) {
        const auto bits = static_cast<unsigned int>(value);
        for (int shift = 24; shift >= 0; shift -= 8) {
            out.push_back(static_cast<char>((bits >> shift) & 0xffU));
        }
    }
    return out;
}

enum class Part { signal, dimension };
enum class Decoder { protocol, protocol2 };

// The fields of the encoded reply that end with the parameter count
std::vector<int> model_fields(Part part)
{
    if (part == Part::signal) {    // data_type, error_type, error_model, errasymmetry
        return {UDA_TYPE_INT, UDA_TYPE_UNKNOWN, ERROR_MODEL_DEFAULT, 0, MAXERRPARAMS};
    }
    return {UDA_TYPE_SHORT, UDA_TYPE_UNKNOWN, ERROR_MODEL_DEFAULT_ASYMMETRIC, 0, MAXERRPARAMS};
}

// A reply with an error model for the signal and for its one dimension, with the maximum number of parameters unless
// another is given. (A negative number is sent as it is, with no parameters, by the ordinary encoder.)
std::vector<char> encoded_reply(Decoder decoder, int version, int signal_count = MAXERRPARAMS,
                                int dimension_count = MAXERRPARAMS, int data_n = 3)
{
    int data[3] = {10, 20, 30};
    short coordinates[3] = {1, 5, 7};
    DIMS dim;
    initDimBlock(&dim);
    dim.data_type = UDA_TYPE_SHORT;
    dim.dim_n = 3;
    dim.dim = reinterpret_cast<char*>(coordinates);
    dim.error_model = ERROR_MODEL_DEFAULT_ASYMMETRIC;
    dim.error_param_n = dimension_count;

    DATA_BLOCK block;
    initDataBlock(&block);
    block.data_type = UDA_TYPE_INT;
    block.data_n = data_n;
    block.data = reinterpret_cast<char*>(data);
    block.rank = data_n > 0 ? 1 : 0;
    block.dims = data_n > 0 ? &dim : nullptr;
    block.error_model = ERROR_MODEL_DEFAULT;
    block.error_param_n = signal_count;
    for (int i = 0; i < MAXERRPARAMS; ++i) {
        block.errparams[i] = static_cast<float>(i + 1);
        dim.errparams[i] = static_cast<float>(100 + i);
    }

    Pipe pipe;
    XDR x;
    make_stream(&x, &pipe, XDR_ENCODE);
    if (decoder == Decoder::protocol2) {
        DATA_BLOCK_LIST list{};
        list.count = 1;
        list.data = &block;
        REQUIRE(protocol2(&x, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, nullptr, nullptr, nullptr, &list, version, nullptr,
                          0, 0) == 0);
        REQUIRE(xdrrec_endofrecord(&x, 1));
    } else {
        REQUIRE(protocol(&x, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_SEND, nullptr, nullptr, nullptr, &block, version, nullptr,
                         nullptr, 0, 0) == 0);
    }
    xdr_destroy(&x);
    return pipe.bytes;
}

void set_count(std::vector<char>& wire, Part part, int count)
{
    const std::vector<char> fields = big_endian(model_fields(part));
    const auto found = std::search(wire.begin(), wire.end(), fields.begin(), fields.end());
    REQUIRE(found != wire.end());
    REQUIRE(std::search(found + 1, wire.end(), fields.begin(), fields.end()) == wire.end());
    const std::vector<char> replacement = big_endian({count});
    std::copy(replacement.begin(), replacement.end(), found + static_cast<std::ptrdiff_t>(fields.size() - 4));
}

// Receive the reply; list is left holding the block, to be freed by the caller
int receive(const std::vector<char>& wire, Decoder decoder, int version, DATA_BLOCK_LIST* list)
{
    Pipe pipe;
    pipe.bytes = wire;
    XDR x;
    make_stream(&x, &pipe, XDR_DECODE);
    int rc;
    if (decoder == Decoder::protocol2) {
        REQUIRE(xdrrec_skiprecord(&x));
        rc = protocol2(&x, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_RECEIVE, nullptr, nullptr, nullptr, list, version, nullptr,
                       0, 0);
    } else {
        list->count = 1;
        list->data = static_cast<DATA_BLOCK*>(malloc(sizeof(DATA_BLOCK)));
        initDataBlock(list->data);
        rc = protocol(&x, UDA_PROTOCOL_DATA_BLOCK_LIST, XDR_RECEIVE, nullptr, nullptr, nullptr, list->data, version,
                      nullptr, nullptr, 0, 0);
    }
    xdr_destroy(&x);
    return rc;
}

} // namespace

TEST_CASE("a received error model with the maximum number of parameters is accepted", "[protocol][error_model]")
{
    const Decoder decoder = GENERATE(Decoder::protocol, Decoder::protocol2);
    const int version = decoder == Decoder::protocol ? 6 : GENERATE(8, 11);

    DATA_BLOCK_LIST list{};
    REQUIRE(receive(encoded_reply(decoder, version), decoder, version, &list) == 0);
    REQUIRE(list.count == 1);
    const DATA_BLOCK& block = list.data[0];
    REQUIRE(block.rank == 1);
    CHECK(block.error_param_n == MAXERRPARAMS);
    CHECK(block.dims[0].error_param_n == MAXERRPARAMS);
    for (int i = 0; i < MAXERRPARAMS; ++i) {
        CHECK(block.errparams[i] == static_cast<float>(i + 1));
        CHECK(block.dims[0].errparams[i] == static_cast<float>(100 + i));
    }
    CHECK(reinterpret_cast<const int*>(block.data)[2] == 30);
    CHECK(reinterpret_cast<const short*>(block.dims[0].dim)[2] == 7);
    freeDataBlockList(&list);
}

TEST_CASE("a received error model with a negative number of parameters has none", "[protocol][error_model]")
{
    const Decoder decoder = GENERATE(Decoder::protocol, Decoder::protocol2);
    const int version = decoder == Decoder::protocol ? 6 : GENERATE(8, 11);
    const Part part = GENERATE(Part::signal, Part::dimension);
    const int signal_count = part == Part::signal ? -1 : MAXERRPARAMS;
    const int dimension_count = part == Part::dimension ? -1 : MAXERRPARAMS;
    INFO("part " << static_cast<int>(part) << ", version " << version);

    DATA_BLOCK_LIST list{};
    REQUIRE(receive(encoded_reply(decoder, version, signal_count, dimension_count), decoder, version, &list) == 0);
    REQUIRE(list.count == 1);
    const DATA_BLOCK& block = list.data[0];
    REQUIRE(block.rank == 1);
    CHECK(block.error_param_n == (part == Part::signal ? 0 : MAXERRPARAMS));
    CHECK(block.dims[0].error_param_n == (part == Part::dimension ? 0 : MAXERRPARAMS));
    CHECK(block.errparams[0] == (part == Part::signal ? 0.0f : 1.0f));
    CHECK(block.dims[0].errparams[0] == (part == Part::dimension ? 0.0f : 100.0f));
    // The rest of the reply is read as usual
    CHECK(reinterpret_cast<const int*>(block.data)[2] == 30);
    CHECK(reinterpret_cast<const short*>(block.dims[0].dim)[2] == 7);
    freeDataBlockList(&list);
}

TEST_CASE("a received error model with too many parameters is refused", "[protocol][error_model]")
{
    const Decoder decoder = GENERATE(Decoder::protocol, Decoder::protocol2);
    const int version = decoder == Decoder::protocol ? 6 : GENERATE(8, 11);
    const Part part = GENERATE(Part::signal, Part::dimension);
    const int count = MAXERRPARAMS + 1;
    INFO("part " << static_cast<int>(part) << ", count " << count << ", version " << version);

    std::vector<char> wire = encoded_reply(decoder, version);
    set_count(wire, part, count);
    DATA_BLOCK_LIST list{};
    const int rc = receive(wire, decoder, version, &list);
    CHECK(rc == UDA_INVALID_ERROR_MODEL);
    // Refused there and then: nothing that follows the model was read
    REQUIRE(list.count == 1);
    if (part == Part::signal) {
        CHECK(list.data[0].data == nullptr);
    } else {
        REQUIRE(list.data[0].dims != nullptr);
        CHECK(list.data[0].dims[0].dim == nullptr);
    }
    freeDataBlockList(&list);
}

// No parameters follow a reply without data, whatever number it gives
TEST_CASE("a received reply without data has no error model parameters", "[protocol][error_model]")
{
    const Decoder decoder = GENERATE(Decoder::protocol, Decoder::protocol2);
    const int version = decoder == Decoder::protocol ? 6 : GENERATE(8, 11);
    const int count = GENERATE(-1, MAXERRPARAMS + 1, 1000000);
    INFO("count " << count << ", version " << version);

    DATA_BLOCK_LIST list{};
    REQUIRE(receive(encoded_reply(decoder, version, count, 0, 0), decoder, version, &list) == 0);
    REQUIRE(list.count == 1);
    CHECK(list.data[0].data_n == 0);
    CHECK(list.data[0].error_model == ERROR_MODEL_DEFAULT);
    CHECK(list.data[0].error_param_n == 0);
    freeDataBlockList(&list);
}

TEST_CASE("without an error model only a count from a plugin can be ignored", "[error_model]")
{
    const int model = GENERATE(ERROR_MODEL_UNKNOWN, ERROR_MODEL_DEFAULT, ERROR_MODEL_UNDEFINED, -1);
    INFO("model " << model);
    DIMS dim;
    initDimBlock(&dim);
    DATA_BLOCK block;
    initDataBlock(&block);
    block.data_n = 3;
    block.rank = 1;
    block.dims = &dim;
    for (auto from : {uda::ErrorParamsFrom::PEER, uda::ErrorParamsFrom::PLUGIN}) {
        block.error_model = dim.error_model = model;
        block.error_param_n = dim.error_param_n = MAXERRPARAMS + 1;
        const bool ignored = from == uda::ErrorParamsFrom::PLUGIN && model == ERROR_MODEL_UNKNOWN;
        CHECK(uda::checkErrorParams(&block, from) == (ignored ? 0 : UDA_INVALID_ERROR_MODEL));
        CHECK(uda::checkDimErrorParams(&block, from) == (ignored ? 0 : UDA_INVALID_ERROR_MODEL));
        CHECK(block.error_param_n == 0);
        CHECK(dim.error_param_n == 0);
    }
}
