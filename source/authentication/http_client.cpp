#include "http_client.h"
#include "auth_error.h"

#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>

#include <curl/curl.h>

#include <common/uda_env_options.hpp>

namespace uda {
namespace authentication {

namespace {

// cURL global init — once per process, never cleaned up (safe for a library).
void ensure_curl_initialized()
{
    static std::once_flag flag;
    std::call_once(flag, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

// No response UDA asks for (discovery documents, JWKS, policy decisions) comes anywhere
// near this. It bounds what a misbehaving endpoint can make the server buffer.
constexpr std::size_t MAX_RESPONSE_BYTES = 4u * 1024u * 1024u;

struct ResponseSink {
    std::string body;
    bool        too_large = false;
    bool        out_of_memory = false;
};

// Called from inside libcurl, which is C: an exception must not unwind through it. Any
// failure is reported by returning a short count, which makes curl abort the transfer with
// CURLE_WRITE_ERROR; the reason is kept in the sink for the error message.
size_t write_callback(void* contents, size_t size, size_t count, void* userdata) noexcept
{
    auto* sink = static_cast<ResponseSink*>(userdata);
    const size_t total = size * count;
    if (total > MAX_RESPONSE_BYTES - sink->body.size()) {
        sink->too_large = true;
        return 0;
    }
    try {
        sink->body.append(static_cast<const char*>(contents), total);
    } catch (...) {
        sink->out_of_memory = true;
        return 0;
    }
    return total;
}

struct CurlEasyDeleter {
    void operator()(CURL* handle) const noexcept { curl_easy_cleanup(handle); }
};
struct CurlSlistDeleter {
    void operator()(curl_slist* list) const noexcept { curl_slist_free_all(list); }
};
using CurlEasyPtr  = std::unique_ptr<CURL, CurlEasyDeleter>;
using CurlSlistPtr = std::unique_ptr<curl_slist, CurlSlistDeleter>;

// curl_slist_append returns null on failure and leaves the original list intact, so the
// owning pointer is only replaced on success.
void append_header(CurlSlistPtr& list, const char* header)
{
    curl_slist* extended = curl_slist_append(list.get(), header);
    if (extended == nullptr) {
        throw AuthError(AuthErrorCode::JwksFetchFailed, "curl_slist_append() failed");
    }
    (void)list.release();
    list.reset(extended);
}

} // anonymous namespace

std::string redact_url(const std::string& url)
{
    const auto q = url.find('?');
    return q == std::string::npos ? url : url.substr(0, q) + "?<redacted>";
}

namespace {

// True when the far end could not be reached or could not serve the request: nothing
// answered, the answer stopped, or a server error. These say the service is down, not that
// it is misconfigured, and they get their own error code so an operator can tell the two
// apart. TLS failures are not included: a certificate problem is configuration.
bool is_unreachable(CURLcode rc, long http_code)
{
    switch (rc) {
        case CURLE_COULDNT_RESOLVE_HOST:
        case CURLE_COULDNT_RESOLVE_PROXY:
        case CURLE_COULDNT_CONNECT:
        case CURLE_OPERATION_TIMEDOUT:
        case CURLE_GOT_NOTHING:
        case CURLE_SEND_ERROR:
        case CURLE_RECV_ERROR:
            return true;
        case CURLE_HTTP_RETURNED_ERROR:
            return http_code >= 500;
        default:
            return false;
    }
}

// Enforce the scheme policy for a request. Returns true when the transfer must be
// restricted to HTTPS, including on redirects.
bool enforce_scheme(const std::string& url, const HttpOptions& opts)
{
    if (!opts.require_https) {
        return false;
    }
    // Parsed as a boolean, so an explicit UDA_SERVER_OIDC_ALLOW_HTTP=0 keeps HTTPS enforced.
    const bool allow_http =
        uda::common::env_config::evaluate_bool_param("UDA_SERVER_OIDC_ALLOW_HTTP", false);
    if (allow_http) {
        return false;
    }
    const bool is_https = url.size() >= 8 && url.compare(0, 8, "https://") == 0;
    if (!is_https) {
        throw AuthError(AuthErrorCode::ConfigInvalid,
            "OIDC fetch rejected non-HTTPS URL '" + redact_url(url) + "' — "
            "set UDA_SERVER_OIDC_ALLOW_HTTP=1 to override (testing only)");
    }
    return true;
}

// The one place UDA's HTTP timeout, redirect, protocol and error policy is applied.
// `body` null means GET; otherwise the body is POSTed as JSON.
std::string perform_request(const std::string& url, const std::string* body,
                            const HttpOptions& opts)
{
    const bool https_only = enforce_scheme(url, opts);
    const char* method    = body ? "POST" : "GET";

    ensure_curl_initialized();
    // Owned from here on: every exit, including an exception, releases the handle and the
    // header list.
    const CurlEasyPtr owned_handle{curl_easy_init()};
    CURL* handle = owned_handle.get();
    if (!handle) {
        throw AuthError(AuthErrorCode::JwksFetchFailed, "curl_easy_init() failed");
    }

    ResponseSink response;
    char errbuf[CURL_ERROR_SIZE] = {};
    CurlSlistPtr headers;

    curl_easy_setopt(handle, CURLOPT_URL,               url.c_str());
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION,     write_callback);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA,         &response);
    curl_easy_setopt(handle, CURLOPT_ERRORBUFFER,       errbuf);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, opts.connect_timeout_ms);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS,        opts.total_timeout_ms);
    curl_easy_setopt(handle, CURLOPT_FAILONERROR,       1L);
#if LIBCURL_VERSION_NUM >= 0x075700
    curl_easy_setopt(handle, CURLOPT_QUICK_EXIT,        opts.abandon_lookup ? 1L : 0L);
#endif
    // A POST is never redirected: its body (for the help plugin, every claim in the
    // caller's token) would be re-sent to wherever the Location header points.
    const bool follow = body == nullptr && opts.max_redirects > 0;
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION,    follow ? 1L : 0L);
    curl_easy_setopt(handle, CURLOPT_MAXREDIRS,         follow ? opts.max_redirects : 0L);
    if (!opts.ca_bundle.empty()) {
        // Replace the system store rather than add to it: CAINFO with no CAPATH, and no native (OS) store. Fail closed:
        // if any of these is not accepted the fetch must not go ahead against the system store. This handle sets no
        // other SSL options, so 0 clears CURLSSLOPT_NATIVE_CA without dropping anything else.
        const CURLcode capath_result = curl_easy_setopt(handle, CURLOPT_CAPATH, nullptr);
        const CURLcode trust[] = {
            curl_easy_setopt(handle, CURLOPT_CAINFO, opts.ca_bundle.c_str()),
            // Backends with no CA-path support (Schannel, Secure Transport) answer CURLE_NOT_BUILT_IN even to a null
            // path; there is no path store to suppress there, so that one answer is fine. CAINFO stays strict.
            capath_result == CURLE_NOT_BUILT_IN ? CURLE_OK : capath_result,
            curl_easy_setopt(handle, CURLOPT_SSL_OPTIONS, 0L),
        };
        for (const CURLcode rc : trust) {
            if (rc != CURLE_OK) {
                throw AuthError(AuthErrorCode::JwksFetchFailed,
                    std::string("HTTP ") + method + " '" + redact_url(url) + "' not attempted: libcurl would not apply "
                    "the configured CA bundle (" + curl_easy_strerror(rc) + "); refusing to fall back to the system store");
            }
        }
    }
    if (https_only) {
        // The scheme check covers only the first URL; stop redirects from downgrading
        // the transfer to plain HTTP (or any other protocol).
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR,       "https");
        curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS,       static_cast<long>(CURLPROTO_HTTPS));
        curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
#endif
    }
    if (body) {
        append_header(headers, "Content-Type: application/json");
        append_header(headers, "Accept: application/json");
        curl_easy_setopt(handle, CURLOPT_HTTPHEADER,    headers.get());
        curl_easy_setopt(handle, CURLOPT_POSTFIELDS,    body->c_str());
        curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
    }

    const CURLcode rc = curl_easy_perform(handle);

    long http_code = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &http_code);

    if (response.too_large) {
        throw AuthError(AuthErrorCode::JwksFetchFailed,
            std::string("HTTP ") + method + " '" + redact_url(url) + "' returned more than "
            + std::to_string(MAX_RESPONSE_BYTES) + " bytes; refusing to buffer it");
    }
    if (response.out_of_memory) {
        throw AuthError(AuthErrorCode::JwksFetchFailed,
            std::string("HTTP ") + method + " '" + redact_url(url) + "': out of memory buffering the response");
    }
    if (rc != CURLE_OK) {
        throw AuthError(is_unreachable(rc, http_code) ? AuthErrorCode::IdpUnreachable
                                                      : AuthErrorCode::JwksFetchFailed,
            std::string("HTTP ") + method + " '" + redact_url(url) + "' failed: " +
            (errbuf[0] ? errbuf : curl_easy_strerror(rc)) +
            (http_code > 0 ? " (HTTP " + std::to_string(http_code) + ")" : ""));
    }
    // CURLOPT_FAILONERROR only fails 4xx/5xx; an unfollowed redirect would otherwise come
    // back as a "successful" empty or HTML body.
    if (http_code >= 300 && http_code < 400) {
        throw AuthError(AuthErrorCode::JwksFetchFailed,
            std::string("HTTP ") + method + " '" + redact_url(url) + "' returned a redirect (HTTP "
            + std::to_string(http_code) + ")" + (body ? "; redirects are not followed for POST" : ""));
    }
    return std::move(response.body);
}

} // anonymous namespace

std::string http_get(const std::string& url, const HttpOptions& opts)
{
    return perform_request(url, nullptr, opts);
}

std::string http_post_json(const std::string& url, const std::string& json_body,
                           const HttpOptions& opts)
{
    return perform_request(url, &json_body, opts);
}

} // namespace authentication
} // namespace uda
