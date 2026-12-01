#include "auth_session.h"

#include <cmath>
#include <limits>

namespace uda {
namespace authentication {

AuthSession make_auth_session(const PayloadType& payload, int clock_skew_seconds)
{
    AuthSession session;
    session.token_backed      = true;
    session.clock_skew_seconds = clock_skew_seconds > 0 ? clock_skew_seconds : 0;

    const auto it = payload.find("exp");
    if (it == payload.end()) {
        return session; // no expiry claim; bounded by the connection only
    }

    // `exp` is a NumericDate: seconds since the epoch, which RFC 7519 allows to be
    // non-integer. A value of any other type is treated as absent, because refusing every
    // request is the wrong response to a claim we merely failed to read. (jwt-cpp has
    // already rejected an expired or malformed exp during verification.)
    if (!it->is_number()) {
        return session;
    }
    const double value = it->get<double>();
    if (std::isfinite(value) && value > 0
            && value < static_cast<double>(std::numeric_limits<std::time_t>::max())) {
        session.expires_at = static_cast<std::time_t>(value);
    }

    return session;
}

} // namespace authentication
} // namespace uda
