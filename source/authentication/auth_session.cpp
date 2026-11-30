#include "auth_session.h"

#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>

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

    // `exp` is a NumericDate — seconds since the epoch. It reaches the payload map as text
    // because the map is flat; anything unparsable is treated as absent, because refusing
    // every request is the wrong response to a claim we merely failed to read.
    //
    // NumericDate may be non-integer ("1.7e+09", "1700000000.5"), so parse as a double and
    // require the whole string to be consumed: stoll would read "1.7e+09" as 1 and expire
    // the session at once.
    const std::string& text = it->second;
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    const bool whole = end != text.c_str() && *end == '\0';
    if (whole && std::isfinite(value) && value > 0
            && value < static_cast<double>(std::numeric_limits<std::time_t>::max())) {
        session.expires_at = static_cast<std::time_t>(value);
    }

    return session;
}

} // namespace authentication
} // namespace uda
