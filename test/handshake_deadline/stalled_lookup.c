/* Preloaded into the server by server_integration.py: looking up STALLED_LOOKUP_HOST takes STALLED_LOOKUP_SECONDS and then
 * fails, as it does while DNS is down.
 *
 * With STALLED_LOOKUP_WAIT set, curl_easy_cleanup() also waits for the lookup to end. That is what libcurl does by itself
 * without CURLOPT_QUICK_EXIT; doing it here tests that case with any libcurl.
 *
 * Programs that the server starts must not load this library. Where macOS does not remove DYLD_INSERT_LIBRARIES for them
 * (System Integrity Protection is off, as on hosted CI runners), its own programs end when they cannot load it: the server
 * runs mkdir at start-up. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <netdb.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <curl/curl.h>

int stalled_lookup_loaded = 1;    /* for preload_child.c */

__attribute__((constructor)) static void not_inherited(void)
{
    unsetenv("DYLD_INSERT_LIBRARIES");
    unsetenv("LD_PRELOAD");
}

static volatile int looking_up = 0;

static int stalled(const char* name)
{
    const char* host = getenv("STALLED_LOOKUP_HOST");
    if (name == NULL || host == NULL || strcmp(name, host) != 0) return 0;
    const char* seconds = getenv("STALLED_LOOKUP_SECONDS");
    looking_up = 1;
    sleep(seconds == NULL ? 0 : (unsigned int)atoi(seconds));
    looking_up = 0;
    return 1;
}

static void wait_for_lookup(void)
{
    while (getenv("STALLED_LOOKUP_WAIT") != NULL && looking_up) usleep(10000);
}

#ifdef __APPLE__

static int my_getaddrinfo(const char* name, const char* service, const struct addrinfo* hints, struct addrinfo** result)
{
    return stalled(name) ? EAI_AGAIN : getaddrinfo(name, service, hints, result);
}

static void my_cleanup(CURL* handle)
{
    wait_for_lookup();
    curl_easy_cleanup(handle);
}

__attribute__((used, section("__DATA,__interpose"))) static struct { const void* replacement; const void* original; }
interposed[] = {
    { (const void*)my_getaddrinfo, (const void*)getaddrinfo },
    { (const void*)my_cleanup, (const void*)curl_easy_cleanup },
};

#else

int getaddrinfo(const char* name, const char* service, const struct addrinfo* hints, struct addrinfo** result)
{
    int (*next)(const char*, const char*, const struct addrinfo*, struct addrinfo**) = dlsym(RTLD_NEXT, "getaddrinfo");
    return stalled(name) ? EAI_AGAIN : next(name, service, hints, result);
}

void curl_easy_cleanup(CURL* handle)
{
    void (*next)(CURL*) = dlsym(RTLD_NEXT, "curl_easy_cleanup");
    wait_for_lookup();
    next(handle);
}

#endif
