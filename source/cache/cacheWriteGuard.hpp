#ifndef UDA_CACHE_CACHEWRITEGUARD_H
#define UDA_CACHE_CACHEWRITEGUARD_H

#include <clientserver/errorLog.h>
#include <logging/logging.h>

namespace uda {
namespace cache {

// Writing a cache is best effort: the data has already been fetched and the request has succeeded, so a failed write
// (memcached refusing an item over its size limit, a cache directory that cannot be written) is a warning in the log,
// once per failure, and adds nothing to the error stack, which the server and the client read as a failed request.
class CacheWriteGuard
{
public:
    explicit CacheWriteGuard(const char* what) : what_(what), mark_(udaNumErrors()) {}
    CacheWriteGuard(const CacheWriteGuard&) = delete;
    CacheWriteGuard& operator=(const CacheWriteGuard&) = delete;
    ~CacheWriteGuard()
    {
        char message[256];
        if (udaDiscardErrorsSince(mark_, message, sizeof(message)) > 0) {
            UDA_LOG(UDA_LOG_WARN, "The %s was not written, the request is not affected: %s\n", what_, message);
        }
    }

private:
    const char* what_;
    int mark_;
};

} // namespace cache
} // namespace uda

#endif // UDA_CACHE_CACHEWRITEGUARD_H
