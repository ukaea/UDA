#pragma once

// Small string helpers shared by the auth config and claim-policy parsers.

#include <string>
#include <string_view>
#include <vector>

#include <common/uda_env_options.hpp>

namespace uda {
namespace authentication {

// Strips spaces and tabs from both ends.
inline std::string trim(std::string_view s)
{
    const auto first = s.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return "";
    }
    const auto last = s.find_last_not_of(" \t");
    return std::string(s.substr(first, last - first + 1));
}

using uda::common::env_config::to_lower;

// Splits on every delimiter, keeping empty fields, so callers that care about position
// ("a::b" has an empty middle field) can see them. A trailing delimiter does not add an
// empty last field.
inline std::vector<std::string> split(std::string_view s, char delim)
{
    std::vector<std::string> result;
    std::size_t start = 0;
    while (start < s.size()) {
        const auto end = s.find(delim, start);
        if (end == std::string_view::npos) {
            result.emplace_back(s.substr(start));
            break;
        }
        result.emplace_back(s.substr(start, end - start));
        start = end + 1;
    }
    return result;
}

// A delimited list as people write it: "RS256, ES256". Items are trimmed and empty items
// are dropped.
inline std::vector<std::string> split_list(std::string_view s, char delim = ',')
{
    std::vector<std::string> result;
    for (const auto& item : split(s, delim)) {
        auto trimmed = trim(item);
        if (!trimmed.empty()) {
            result.push_back(std::move(trimmed));
        }
    }
    return result;
}

} // namespace authentication
} // namespace uda
