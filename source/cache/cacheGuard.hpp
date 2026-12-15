#ifndef UDA_CACHE_CACHEGUARD_H
#define UDA_CACHE_CACHEGUARD_H

#include <atomic>

#include <clientserver/errorLog.h>
#include <clientserver/errorLogInternal.h>
#include <logging/logging.h>

namespace uda {
namespace cache {

// Using a cache is best effort: the request does not depend on it, so a failed read or write (memcached refusing an
// item over its size limit, a cache directory that cannot be written) is a warning in the log and adds nothing to the
// error stack, which the server and the client read as a failed request. Errors already on the stack are untouched.
// The first failure of each kind (read, write) in the process is logged at WARN, later ones at DEBUG with the number so far, so that a cache that
// cannot be used does not fill the log.
class CacheGuard
{
public:
    enum class Use { READ, WRITE };

    // action: what is being attempted, e.g. "write of the memcache entry". Reads and writes count their failures
    // separately, so a harmless failed read cannot use up the one WARN a later failed write should get.
    CacheGuard(const char* action, Use use) : action_(action), use_(use), mark_(udaNumErrors()) {}
    CacheGuard(const CacheGuard&) = delete;
    CacheGuard& operator=(const CacheGuard&) = delete;
    ~CacheGuard()
    {
        char message[256];
        if (udaDiscardErrorsSince(mark_, message, sizeof(message)) > 0) {
            static std::atomic<unsigned> read_failures{0};
            static std::atomic<unsigned> write_failures{0};
            const unsigned count = ++(use_ == Use::READ ? read_failures : write_failures);
            if (count == 1) {
                UDA_LOG(UDA_LOG_WARN, "The %s failed, the request is not affected: %s "
                                      "(further cache failures are logged at debug level)\n", action_, message);
            } else {
                UDA_LOG(UDA_LOG_DEBUG, "The %s failed, the request is not affected: %s (cache failure %u)\n", action_,
                        message, count);
            }
        }
    }

private:
    const char* action_;
    Use use_;
    int mark_;
};

} // namespace cache
} // namespace uda

#endif // UDA_CACHE_CACHEGUARD_H
