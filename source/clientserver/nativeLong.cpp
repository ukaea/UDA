#include "nativeLong.h"

#include "udaTypes.h"

#include <cstdint>
#include <cstring>

namespace {

// The bits set in any element
template <typename T>
uint64_t unionOfBits(const char* data, size_t count)
{
    T bits = 0;
    for (size_t i = 0; i < count; ++i) {
        T value;
        memcpy(&value, data + i * sizeof(T), sizeof(T));
        bits |= value;
    }
    return bits;
}

uint64_t unionOfBits(const char* data, size_t count, size_t long_size)
{
    if (data == nullptr) {
        return 0;
    }
    return long_size == 8 ? unionOfBits<uint64_t>(data, count) : unionOfBits<uint32_t>(data, count);
}

} // namespace

const char* const uda::AMBIGUOUS_LONG_FROM_SERVER =
    "The server sent a LONG value that is either negative or 2147483648 or above, without saying which: "
    "server version 2.10.1 or later is required to read these data";

const char* const uda::AMBIGUOUS_LONG_FROM_CLIENT =
    "The client sent a LONG value that is either negative or 2147483648 or above, without saying which: "
    "client version 2.10.1 or later is required to put these data";

int uda::nativeLongSendType(int type, const char* data, const char* second, size_t count, size_t long_size)
{
    if (type != UDA_TYPE_LONG && type != UDA_TYPE_UNSIGNED_LONG) {
        return type;
    }
    const uint64_t bits = unionOfBits(data, count, long_size) | unionOfBits(second, count, long_size);
    if (type == UDA_TYPE_UNSIGNED_LONG) {
        return (bits >> 32) != 0 ? UDA_TYPE_UNSIGNED_LONG64 : type;
    }
    if ((bits >> 31) == 0) {
        return type;
    }
    return long_size == 8 ? UDA_TYPE_LONG64 : UDA_TYPE_INT;
}

bool uda::isAmbiguousLong(int type, const char* data, size_t count, size_t long_size)
{
    return type == UDA_TYPE_LONG && (unionOfBits(data, count, long_size) >> 31) != 0;
}

bool uda::hasAmbiguousLong(const DATA_BLOCK& block)
{
    const size_t count = block.data_n > 0 ? static_cast<size_t>(block.data_n) : 0;
    return isAmbiguousLong(block.data_type, block.data, count) ||
           isAmbiguousLong(block.error_type, block.errhi, count) ||
           (block.errasymmetry && isAmbiguousLong(block.error_type, block.errlo, count));
}

bool uda::hasAmbiguousLong(const PUTDATA_BLOCK& block)
{
    return isAmbiguousLong(block.data_type, block.data, block.count);
}
