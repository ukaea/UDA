#ifndef UDA_CACHE_MEMCACHE_H
#define UDA_CACHE_MEMCACHE_H

#include <clientserver/udaStructs.h>
#include <structures/genStructs.h>
#include <clientserver/export.h>

namespace uda {
namespace cache {

struct UdaCache;

// Whether the server may use its cache for a connection, given UDA_SERVER_AUTHENTICATION.
//
// A cache entry is keyed on the request and the client's settings, not on who is asking, and the server's plugins and
// claim policy can give different callers different data for the same request. Once the server authenticates callers
// (any value of UDA_SERVER_AUTHENTICATION) a cached reply could be handed to a caller the claim policy would have
// refused, so there is no server cache at all. The cache and its memcached must be private to the server and trusted.
inline bool cache_allowed_with_authentication(const char* authentication_mode)
{
    return authentication_mode == nullptr || authentication_mode[0] == '\0';
}

UdaCache* open_cache();

void free_cache();

int cache_write(uda::cache::UdaCache* cache, const REQUEST_DATA* request_data, DATA_BLOCK* data_block,
                LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist,
                ENVIRONMENT environment, int protocolVersion, uint32_t flags,
                LOGSTRUCTLIST* log_struct_list, unsigned int private_flags, int malloc_source);

DATA_BLOCK* cache_read(uda::cache::UdaCache* cache, const REQUEST_DATA* request_data, LOGMALLOCLIST* logmalloclist,
                       USERDEFINEDTYPELIST* userdefinedtypelist, ENVIRONMENT environment, int protocolVersion,
                       uint32_t flags, LOGSTRUCTLIST* log_struct_list, unsigned int private_flags, int malloc_source);

}
}

#endif // UDA_CACHE_MEMCACHE_H
