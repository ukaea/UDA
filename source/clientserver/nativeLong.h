#ifndef UDA_CLIENTSERVER_NATIVELONG_H
#define UDA_CLIENTSERVER_NATIVELONG_H

// How data, error and put arrays of the native long types are sent and received. Internal: not installed.
//
// UDA_TYPE_LONG and UDA_TYPE_UNSIGNED_LONG have 32 bits on the wire, whatever the size of the sender's long, and only
// the low 32 bits of a longer value are written. So the same LONG element can stand for a negative value or for one of
// 2^31 or more, and the receiver cannot tell which. From 2.10.1 a sender uses another type code for an array with such
// a value, and a receiver refuses a LONG array in which one arrives.
//
// Dimensions are not covered: they have rules of their own (widen_for_wire in compressDim.cpp).

#include "udaStructs.h"

#include <cstddef>

namespace uda {

// The type code under which an array must be sent, given its values; usually `type` itself. The array is sent as it
// is: the type returned has the same layout in memory. `second` is an optional further array under the same type code.
//   8-byte long: LONG64 if a LONG is negative or 2^31 or more; UNSIGNED_LONG64 if an UNSIGNED_LONG is 2^32 or more
//   4-byte long: INT if a LONG is negative; an INT has the same bytes on the wire and is always read as signed
int nativeLongSendType(int type, const char* data, const char* second, size_t count, size_t long_size = sizeof(long));

// True if a received array holds a LONG whose top wire bit is set. The size of the receiver's long makes no difference:
// what is uncertain is the value the sender had.
bool isAmbiguousLong(int type, const char* data, size_t count, size_t long_size = sizeof(long));

// The same for the data and the error arrays of a received block, and for a received put block
bool hasAmbiguousLong(const DATA_BLOCK& block);
bool hasAmbiguousLong(const PUTDATA_BLOCK& block);

// The messages for UDA_AMBIGUOUS_LONG, naming the side to upgrade
extern const char* const AMBIGUOUS_LONG_FROM_SERVER;
extern const char* const AMBIGUOUS_LONG_FROM_CLIENT;

// While in scope, `type` is the type code its array must be sent under. The caller's is restored at the end.
class NativeLongSendScope
{
  public:
    NativeLongSendScope(int& type, const char* data, const char* second, size_t count) : type_(type), saved_(type)
    {
        type_ = nativeLongSendType(type, data, second, count);
    }
    ~NativeLongSendScope() { type_ = saved_; }
    NativeLongSendScope(const NativeLongSendScope&) = delete;
    NativeLongSendScope& operator=(const NativeLongSendScope&) = delete;

  private:
    int& type_;
    int saved_;
};

// The same for the data and the errors of a block
class DataBlockLongSendScope
{
  public:
    explicit DataBlockLongSendScope(DATA_BLOCK& block)
        : data_(block.data_type, block.data, nullptr, count(block)),
          errors_(block.error_type, block.errhi, block.errasymmetry ? block.errlo : nullptr, count(block))
    {
    }

  private:
    static size_t count(const DATA_BLOCK& block) { return block.data_n > 0 ? static_cast<size_t>(block.data_n) : 0; }

    NativeLongSendScope data_;
    NativeLongSendScope errors_;
};

} // namespace uda

#endif // UDA_CLIENTSERVER_NATIVELONG_H
