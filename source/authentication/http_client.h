#pragma once

// UDA's outbound HTTP requests (GET, and POST with a JSON body).
//
// Deliberately a standalone translation unit: the OIDC server code and the help plugin
// both need it, but they are linked into different libraries, and the UDA client library
// is intentionally free of any libcurl dependency. Keeping it here means there is still
// only one place where UDA's HTTP timeout, redirect and error policy is defined.

#include <string>

namespace uda {
namespace authentication {

// Options for http_get. The defaults are the OIDC discovery/JWKS policy.
struct HttpOptions {
    // Short, because a connection that has not authenticated can make the server fetch from the identity provider:
    // a slow or unreachable provider must cost seconds, not tens of seconds, per fetch.
    long connect_timeout_ms = 2000;
    long total_timeout_ms   = 5000;
    long max_redirects      = 3;
    // When true, a non-HTTPS URL is rejected outright unless UDA_SERVER_OIDC_ALLOW_HTTP=1.
    // Callers talking to a local, deployment-private service (the help plugin's
    // authorisation endpoint, say) set this false.
    bool require_https      = true;
    // PEM file of the CA(s) that sign the server's certificate. Empty: the system trust store, as ever. When set it
    // REPLACES the system store for this request (CURLOPT_CAINFO, with no CAPATH), redirects included, so a
    // provider on a private CA is trusted without trusting every public CA for it, and the converse.
    std::string ca_bundle;
    // Do not wait, after a timeout, for a name lookup that is still running: libcurl otherwise waits for its resolver
    // thread, so a stalled DNS server holds the caller for longer than the timeouts above. The thread is left behind,
    // so this is for a process that is about to end. No effect before libcurl 7.87.
    bool abandon_lookup     = false;
};

// Fails on HTTP 4xx/5xx, follows redirects up to the configured limit (GET only).
// Throws AuthError(ConfigInvalid) for a rejected scheme, AuthError(IdpUnreachable) when the
// server cannot be reached, times out or answers 5xx, and AuthError(JwksFetchFailed) for any
// other transfer or HTTP failure.
// The same policy applies to both: scheme check, HTTPS-only redirects when HTTPS is
// required, timeouts, and query strings redacted from error messages.
std::string http_get(const std::string& url, const HttpOptions& opts = {});

// POSTs `json_body` (already serialised) with Content-Type: application/json.
// Never follows a redirect, whatever max_redirects says: the body would be re-sent to
// the redirect target. A 3xx response is reported as a failure.
std::string http_post_json(const std::string& url, const std::string& json_body,
                           const HttpOptions& opts = {});

// `url` with its query string replaced by "?<redacted>", for logs and error messages: a
// query can carry claim values or other data that should not end up in server logs.
std::string redact_url(const std::string& url);

} // namespace authentication
} // namespace uda
