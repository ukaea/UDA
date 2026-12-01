#pragma once

// Claim access — the one implementation of "read a value out of a verified JWT payload".
//
// Both the server-side claim policy (claim_policy.cpp, driven by required_claims) and the
// plugin-facing helpers (authPayloadPath / authPayloadContains in plugins/udaPlugin.cpp)
// resolve claim paths against the verified claims with this code, so there is one path
// language to learn.
//
// The claims are the token payload as JSON (see claims.h). Paths navigate it directly:
// nothing is re-parsed and nothing is copied until a caller asks for text.
//
// Path syntax
// -----------
//   preferred_username              top-level claim
//   realm_access.roles              navigate into a nested object
//   realm_access.roles[0]           index into an array
//   resource_access.uda-client.roles[1]
//   wlcg\.groups                    a literal dot in a claim name, backslash-escaped

#include "claims.h"

#include <optional>
#include <string>
#include <vector>

namespace uda {
namespace authentication {

// Kept for source compatibility with code written against the earlier flat map.
using ClaimMap = PayloadType;

// The JSON value at `path`, or nullptr if any component is missing, an index is out of
// range, or a component is applied to a value that cannot be navigated. The pointer is into
// `claims` and is valid for as long as `claims` is.
const nlohmann::json* find_claim(const PayloadType& claims, const std::string& path);

// A claim value as text: a string unquoted, anything else as its JSON serialisation.
std::string claim_to_string(const nlohmann::json& value);

// The claim at `path` as text (see claim_to_string), or nullopt if it is not present.
std::optional<std::string> resolve_claim(const PayloadType& claims, const std::string& path);

// Element membership: if value is an array, is needle one of its elements? Otherwise, is
// needle one of the whitespace-delimited tokens of the value's text? (Never a substring:
// "admin" does not match "nonadmin".)
bool claim_contains_element(const nlohmann::json& value, const std::string& needle);

// Word membership: is word one of value's whitespace-delimited tokens?
// This is the right test for space-delimited claims such as `scope`.
bool claim_contains_word(const std::string& value, const std::string& word);

// Convenience: resolve `path`, then test membership. Arrays (realm_access.roles) are tested
// for element membership and everything else as a space-delimited string (scope), so the
// caller does not have to choose.
bool claim_contains(const PayloadType& claims, const std::string& path, const std::string& needle);

// Split a claim path into its components, honouring backslash-escaped dots.
// Exposed for testing.
std::vector<std::string> split_claim_path(const std::string& path);

} // namespace authentication
} // namespace uda
