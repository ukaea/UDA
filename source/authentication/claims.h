#pragma once

// The verified claims of a bearer token.
//
// This is the token payload exactly as the issuer signed it: a JSON object whose claims keep
// their JSON types. `exp` is a number, `email_verified` a boolean, `realm_access` an object.
// Nothing is flattened to text, so nothing has to be parsed back.
//
// A connection without a verified token carries an empty object, never null.

#include <nlohmann/json.hpp>

namespace uda {
namespace authentication {

using PayloadType = nlohmann::json;

// The claims of a connection with no verified token.
inline PayloadType no_claims()
{
    return nlohmann::json::object();
}

} // namespace authentication
} // namespace uda

// What IDAM_PLUGIN_INTERFACE::auth_payload points at. Opaque to C (pluginStructs.h only
// declares it); plugins read the claims through the authPayload* helpers in udaPlugin.h.
struct AuthPayload {
    const uda::authentication::PayloadType* auth_payload;
};
