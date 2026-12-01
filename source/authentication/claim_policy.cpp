#include "claim_policy.h"
#include "claim_access.h"

#include <algorithm>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace uda {
namespace authentication {

using PayloadMap = PayloadType;

namespace {

ClaimOp parse_op(const std::string& s)
{
    std::string lower = s;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "exists")        return ClaimOp::Exists;
    if (lower == "equals")        return ClaimOp::Equals;
    if (lower == "contains")      return ClaimOp::Contains;
    if (lower == "contains_word") return ClaimOp::ContainsWord;
    if (lower == "contains_any")  return ClaimOp::ContainsAny;
    throw std::invalid_argument("Unknown claim op: " + s);
}

std::string trim(const std::string& s)
{
    const auto first = s.find_first_not_of(" \t");
    if (first == std::string::npos) return "";
    const auto last = s.find_last_not_of(" \t");
    return s.substr(first, last - first + 1);
}

bool is_op_name(const std::string& s)
{
    try {
        parse_op(s);
        return true;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

// True for the schemes that put colons inside a claim name: http(s) URLs and URNs.
bool is_uri_scheme(const std::string& s)
{
    std::string lower = s;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    return lower == "https" || lower == "http" || lower == "urn";
}

std::vector<std::string> split(const std::string& s, char delim)
{
    std::vector<std::string> result;
    std::istringstream ss(s);
    std::string token;
    while (std::getline(ss, token, delim)) {
        result.push_back(token);
    }
    return result;
}

bool check_rule(const ClaimRule& rule, const PayloadMap& payload, std::string& error)
{
    const nlohmann::json* maybe_val = find_claim(payload, rule.path);

    switch (rule.op) {
        case ClaimOp::Exists:
            if (!maybe_val) {
                error = "Required claim '" + rule.path + "' is missing";
                return false;
            }
            return true;

        case ClaimOp::Equals:
            if (!maybe_val) {
                error = "Required claim '" + rule.path + "' is missing";
                return false;
            }
            if (claim_to_string(*maybe_val) != rule.value) {
                error = "Claim '" + rule.path + "' has unexpected value (expected '" + rule.value + "')";
                return false;
            }
            return true;

        case ClaimOp::Contains:
            if (!maybe_val) {
                error = "Required claim '" + rule.path + "' is missing";
                return false;
            }
            if (!claim_contains_element(*maybe_val, rule.value)) {
                error = "Claim '" + rule.path + "' does not contain '" + rule.value + "'";
                return false;
            }
            return true;

        case ClaimOp::ContainsWord:
            if (!maybe_val) {
                error = "Required claim '" + rule.path + "' is missing";
                return false;
            }
            if (!claim_contains_word(claim_to_string(*maybe_val), rule.value)) {
                error = "Claim '" + rule.path + "' does not contain word '" + rule.value + "'";
                return false;
            }
            return true;

        case ClaimOp::ContainsAny: {
            if (!maybe_val) {
                error = "Required claim '" + rule.path + "' is missing";
                return false;
            }
            const auto options = split(rule.value, ',');
            for (const auto& raw : options) {
                const auto opt = trim(raw);
                if (!opt.empty() && claim_contains_element(*maybe_val, opt)) return true;
            }
            error = "Claim '" + rule.path + "' does not contain any of '" + rule.value + "'";
            return false;
        }
    }
    return false;
}

} // namespace

ClaimPolicy ClaimPolicy::parse(const std::string& spec)
{
    ClaimPolicy policy;
    if (spec.empty()) return policy;

    const auto rule_strs = split(spec, ';');
    for (const auto& raw_rule : rule_strs) {
        // Whitespace around a rule ("a:exists; b:exists") is formatting, not part of a path.
        const std::string rule_str = trim(raw_rule);
        if (rule_str.empty()) continue;

        const auto parts = split(rule_str, ':');
        if (parts.size() < 2) {
            throw std::invalid_argument(
                "Malformed claim rule (expected path:op[:value]): " + rule_str);
        }

        // A URL- or URN-namespaced claim name ("https://example.com/roles",
        // "urn:example:groups") contains colons itself, so for those the op is the first
        // later segment that names a known op. Every other path is a single segment and
        // the op must follow it directly: searching further would quietly turn a mistyped
        // op ("groups:containz:exists") into part of the path. Anything after the op is
        // the value, colons included.
        size_t op_idx = 1;
        if (is_uri_scheme(trim(parts[0]))) {
            while (op_idx < parts.size() && !is_op_name(trim(parts[op_idx]))) {
                ++op_idx;
            }
        }
        if (op_idx == parts.size()) {
            // No known op anywhere: report the conventional position.
            parse_op(trim(parts[1]));
        }

        ClaimRule rule;
        rule.path = parts[0];
        for (size_t i = 1; i < op_idx; ++i) {
            rule.path += ':' + parts[i];
        }
        rule.path = trim(rule.path);
        rule.op   = parse_op(trim(parts[op_idx]));

        if (parts.size() > op_idx + 1) {
            rule.value = parts[op_idx + 1];
            for (size_t i = op_idx + 2; i < parts.size(); ++i) {
                rule.value += ':' + parts[i];
            }
        } else if (rule.op != ClaimOp::Exists) {
            throw std::invalid_argument(
                "Claim rule op '" + trim(parts[op_idx]) + "' requires a value: " + rule_str);
        }

        policy.rules_.push_back(std::move(rule));
    }
    return policy;
}

bool ClaimPolicy::check(const PayloadMap& payload, std::string& error) const
{
    for (const auto& rule : rules_) {
        if (!check_rule(rule, payload, error)) {
            return false;
        }
    }
    return true;
}

} // namespace authentication
} // namespace uda
