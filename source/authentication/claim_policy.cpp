#include "claim_policy.h"
#include "claim_access.h"
#include "string_utils.h"

#include <optional>
#include <stdexcept>

namespace uda {
namespace authentication {

namespace {

ClaimOp parse_op(const std::string& s)
{
    const std::string lower = to_lower(s);
    if (lower == "exists")        return ClaimOp::Exists;
    if (lower == "equals")        return ClaimOp::Equals;
    // contains_word is the same test as contains, under the name that reads naturally for
    // a space-delimited claim such as scope.
    if (lower == "contains" || lower == "contains_word") return ClaimOp::Contains;
    if (lower == "contains_any")  return ClaimOp::ContainsAny;
    throw std::invalid_argument("Unknown claim op: " + s);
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
    const std::string lower = to_lower(s);
    return lower == "https" || lower == "http" || lower == "urn";
}

bool check_rule(const ClaimRule& rule, const PayloadType& payload, std::string& error)
{
    const nlohmann::json* value = find_claim(payload, rule.path);
    if (value == nullptr) {
        error = "Required claim '" + rule.path + "' is missing";
        return false;
    }

    switch (rule.op) {
        case ClaimOp::Exists:
            return true;

        case ClaimOp::Equals:
            if (claim_to_string(*value) != rule.value) {
                error = "Claim '" + rule.path + "' has unexpected value (expected '" + rule.value + "')";
                return false;
            }
            return true;

        case ClaimOp::Contains:
            if (!claim_contains_element(*value, rule.value)) {
                error = "Claim '" + rule.path + "' does not contain '" + rule.value + "'";
                return false;
            }
            return true;

        case ClaimOp::ContainsAny:
            for (const auto& option : split_list(rule.value)) {
                if (claim_contains_element(*value, option)) {
                    return true;
                }
            }
            error = "Claim '" + rule.path + "' does not contain any of '" + rule.value + "'";
            return false;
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

        // split() drops a trailing empty field, so "sub:equals:a:" would read as value "a".
        // A rule never needs to end in a colon; refuse it rather than change its meaning.
        if (rule_str.back() == ':') {
            throw std::invalid_argument(
                "Malformed claim rule (must not end in ':'): " + rule_str);
        }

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

        if (rule.op == ClaimOp::Exists) {
            // exists tests presence only. A value ("groups:exists:admin") would be silently
            // dropped and read as stricter than it is, so it is refused.
            if (parts.size() > op_idx + 1) {
                throw std::invalid_argument(
                    "Claim rule op 'exists' takes no value (use equals or contains): " + rule_str);
            }
        } else if (parts.size() > op_idx + 1) {
            rule.value = parts[op_idx + 1];
            for (size_t i = op_idx + 2; i < parts.size(); ++i) {
                rule.value += ':' + parts[i];
            }
        } else {
            throw std::invalid_argument(
                "Claim rule op '" + trim(parts[op_idx]) + "' requires a value: " + rule_str);
        }

        policy.rules_.push_back(std::move(rule));
    }
    return policy;
}

bool ClaimPolicy::check(const PayloadType& payload, std::string& error) const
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
