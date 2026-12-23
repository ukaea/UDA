#pragma once

#include "auth_error.h"
#include "claims.h"
#include "http_client.h"
#include "jwks_cache.h"
#include "oidc_config.h"

#include <functional>
#include <string>

namespace uda {
namespace authentication {

// HTTP GET function: given a URL, returns the response body or throws on failure.
// The default implementation uses cURL, enforces HTTPS, and sets timeouts.
// Injectable for unit tests via authenticate(token, cfg, fetcher).
using HttpFetcher = std::function<std::string(const std::string& url)>;

// Default HTTP fetcher for one provider's OIDC discovery and JWKS: http_get with the OIDC policy and the provider's
// ca_bundle (when set) in place of the system trust store. There is deliberately no fetcher without a provider, so no
// caller can fetch with no bundle. remaining_ms, if given, says how long the caller has left (-1: no limit): each request
// takes no longer than that, or than its own timeout. Throws AuthError(DiscoveryFailed|JwksFetchFailed, ...) on network or HTTP error.
HttpFetcher curl_http_fetcher(const OidcConfig& cfg, std::function<long long()> remaining_ms = {});

// Validate a bearer token using the provided OIDC config and HTTP fetcher.
// This is the primary testable entry point — inject a mock fetcher in tests.
// Throws AuthError on any validation failure; never logs the raw token value.
// JWKS is cached process-globally with TTL UDA_SERVER_OIDC_JWKS_CACHE_TTL (default 300s).
PayloadType authenticate(const std::string& token,
                         const OidcConfig& cfg,
                         const HttpFetcher& fetcher);

// Four-argument overload: same as above but uses an explicit JwksCache instead of the
// process-global one. Construct a fresh JwksCache(ttl_s) per test for full isolation.
PayloadType authenticate(const std::string& token,
                         const OidcConfig& cfg,
                         const HttpFetcher& fetcher,
                         JwksCache& cache);

// Choose the provider that must verify `token`.
//
// With one provider there is no choice to make: it is returned without looking at the token,
// which keeps a single-provider server exactly as strict, or as lenient, as it is configured
// to be. With several, the token's issuer (`iss`, read before verification) must exactly equal
// one provider's configured issuer, and that provider is returned. The token is then verified
// against that provider's keys, audience and claim policy, so an unverified `iss` only ever
// chooses between issuers the operator already trusts. Nothing is fetched from a URL the
// token supplies.
//
// Throws AuthError(TokenInvalid) for a token that cannot be decoded, and
// AuthError(TokenBadIssuer) for one with no issuer or an issuer that is not configured.
const OidcConfig& select_provider(const AuthConfig& config, const std::string& token);

} // namespace authentication
} // namespace uda
