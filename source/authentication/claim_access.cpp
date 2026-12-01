#include "claim_access.h"

#include <sstream>

namespace uda {
namespace authentication {

using json = nlohmann::json;

namespace {

// One path component, with its optional array index: "roles[0]" → ("roles", 0).
struct Component {
    std::string key;
    int         index = -1; // -1 = no index
};

Component parse_component(const std::string& s)
{
    const auto open = s.rfind('[');
    if (open == std::string::npos || s.empty() || s.back() != ']') {
        return {s, -1};
    }
    const std::string idx_str = s.substr(open + 1, s.size() - open - 2);
    if (idx_str.empty() || idx_str.find_first_not_of("0123456789") != std::string::npos) {
        return {s, -1}; // malformed index — treat the whole token as a key name
    }
    try {
        return {s.substr(0, open), std::stoi(idx_str)};
    } catch (...) {
        return {s, -1};
    }
}

// Step into `cur` by one component. Returns nullptr if the step cannot be taken.
const json* step(const json* cur, const Component& comp)
{
    if (cur == nullptr || !cur->is_object()) {
        return nullptr;
    }
    const auto found = cur->find(comp.key);
    if (found == cur->end()) {
        return nullptr;
    }
    cur = &*found;
    if (comp.index < 0) {
        return cur;
    }
    if (!cur->is_array() || static_cast<std::size_t>(comp.index) >= cur->size()) {
        return nullptr;
    }
    return &(*cur)[static_cast<std::size_t>(comp.index)];
}

} // anonymous namespace

std::vector<std::string> split_claim_path(const std::string& path)
{
    std::vector<std::string> parts;
    std::string current;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const char c = path[i];
        if (c == '\\' && i + 1 < path.size() && path[i + 1] == '.') {
            current += '.'; // escaped dot — part of the claim name, not a separator
            ++i;
        } else if (c == '.') {
            parts.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    parts.push_back(current);
    return parts;
}

const json* find_claim(const PayloadType& claims, const std::string& path)
{
    if (path.empty()) {
        return nullptr;
    }
    const json* cur = &claims;
    for (const auto& part : split_claim_path(path)) {
        cur = step(cur, parse_component(part));
        if (cur == nullptr) {
            return nullptr;
        }
    }
    return cur;
}

std::string claim_to_string(const json& value)
{
    if (value.is_string()) {
        return value.get_ref<const std::string&>();
    }
    // `replace` rather than throwing: a claim with invalid UTF-8 is still reportable.
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::optional<std::string> resolve_claim(const PayloadType& claims, const std::string& path)
{
    const json* value = find_claim(claims, path);
    if (value == nullptr) {
        return std::nullopt;
    }
    return claim_to_string(*value);
}

bool claim_contains_element(const json& value, const std::string& needle)
{
    if (value.is_array()) {
        for (const auto& elem : value) {
            if (elem.is_string() ? elem.get_ref<const std::string&>() == needle
                                 : claim_to_string(elem) == needle) {
                return true;
            }
        }
        return false;
    }
    // A string claim matches on whole whitespace-delimited tokens, never on substrings:
    // "contains:admin" must not accept "nonadmin" or "/admin-requests".
    return claim_contains_word(claim_to_string(value), needle);
}

bool claim_contains_word(const std::string& value, const std::string& word)
{
    std::istringstream ss(value);
    std::string token;
    while (ss >> token) {
        if (token == word) {
            return true;
        }
    }
    return false;
}

bool claim_contains(const PayloadType& claims, const std::string& path, const std::string& needle)
{
    const json* value = find_claim(claims, path);
    return value != nullptr && claim_contains_element(*value, needle);
}

} // namespace authentication
} // namespace uda
