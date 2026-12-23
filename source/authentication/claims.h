#pragma once

// The verified claims of a bearer token.
//
// This is the token payload exactly as the issuer signed it: a JSON object whose claims keep
// their JSON types. `exp` is a number, `email_verified` a boolean, `realm_access` an object.
// Nothing is flattened to text, so nothing has to be parsed back.
//
// A connection without a verified token carries an empty object, never null.

#include <string>

#include <nlohmann/json.hpp>

namespace uda {
namespace authentication {

using PayloadType = nlohmann::json;

// The claims of a connection with no verified token.
inline PayloadType no_claims()
{
    return nlohmann::json::object();
}

// The sub claim of verified claims, or "" when there is none or it is not a string.
inline std::string verified_sub(const PayloadType& claims)
{
    const auto it = claims.find("sub");
    return (it != claims.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

// `text` made safe to put in a log line: control and non-ASCII bytes become '?', and the length is bounded.
inline std::string for_log_line(const std::string& text, std::size_t max_len = 256)
{
    std::string out;
    for (const char c : text) {
        if (out.size() == max_len) {
            out += "...";
            break;
        }
        out += (c >= 0x20 && c < 0x7f) ? c : '?';
    }
    return out;
}

} // namespace authentication
} // namespace uda

// What IDAM_PLUGIN_INTERFACE::auth_payload points at. Opaque to C (pluginStructs.h only
// declares it); plugins read the claims through the authPayload* helpers in udaPlugin.h.
struct AuthPayload {
    const uda::authentication::PayloadType* auth_payload;
};
