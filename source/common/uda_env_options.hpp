#pragma once

#include <cstdlib>
#include <string>
#include <string_view>
#include <algorithm>
#include <cctype>
#include <vector>
#include <optional>
#include <functional>
#include <utility>

namespace uda::common::env_config {

inline std::string to_lower(std::string_view text) {
    std::string lower(text);
    std::transform(lower.begin(), lower.end(), lower.begin(), [] (unsigned char c) { return std::tolower(c); });
    return lower;
}

// std::getenv needs a null-terminated name, which a string_view does not guarantee.
inline const char* get_env(std::string_view var_name) {
    return std::getenv(std::string(var_name).c_str());
}

const std::vector<std::string> truthy_values = {"1", "true", "yes", "on"};
const std::vector<std::string> falsey_values = {"0", "false", "no", "off"};

// Case-insensitive: true if val is one of accepted_values.
inline bool strings_match(std::string_view val, const std::vector<std::string>& accepted_values) {
    const std::string value = to_lower(val);
    return std::any_of(accepted_values.begin(), accepted_values.end(),
                       [&] (const std::string& accepted) { return value == to_lower(accepted); });
}

inline bool match_custom_values(std::string_view var_name, const std::vector<std::string>& accepted_values,
                                bool default_value=false) {
    const char* value = get_env(var_name);
    if (value == nullptr) {
        return default_value;
    }
    return strings_match(value, accepted_values);
}

inline std::optional<std::string> 
get_custom_param(std::string_view var_name, const std::vector<std::string>& accepted_values) {
    const char* value = get_env(var_name);
    if (value == nullptr) {
        return {};
    }
    if (strings_match(value, accepted_values)) {
        return value;
    }
    return {};
}

// The one meaning of a boolean setting's text: true for 1, true, yes or on, false for 0, false, no or off, in any case.
// Anything else, the empty string included, is not a boolean: callers decide what that means for their setting.
inline std::optional<bool> parse_bool(std::string_view text) {
    if (strings_match(text, truthy_values)) {
        return true;
    }
    if (strings_match(text, falsey_values)) {
        return false;
    }
    return std::nullopt;
}

inline bool evaluate_bool_param(std::string_view var_name, bool default_value=false) {

    const char* val = get_env(var_name);
    if (val == nullptr) {
        return default_value;
    }
    return parse_bool(val).value_or(default_value);
}

// ---------------------------------------------------------------------------------------------------------------
// Environment settings with a defined meaning for every state of the variable.
//
// A setting has three states, and each call says what the setting is in each of the two the environment cannot
// decide for itself:
//   - set to a recognised value:  that value applies;
//   - UNSET (absent or empty):    unset_value applies, silently;
//   - INVALID (set, unrecognised): invalid_value applies, and one warning names the variable, the text found and the
//     value applied. A setting whose invalid value is dangerous to guess should not use this (see UDA_LANDLOCK, which
//     refuses to start).
// Defaults live with the caller, in code. The warning goes to the sink passed in, so each library can use its own
// logger (UDA_LOG is per library, and stderr is not safe for a server run from inetd); with no sink the warning is
// dropped.
using WarnFn = std::function<void(const std::string&)>;

inline const char* get_setting(std::string_view var_name) {
    const char* value = get_env(var_name);
    return (value == nullptr || value[0] == '\0') ? nullptr : value;
}

inline std::string invalid_setting_message(std::string_view var_name, std::string_view value,
                                           std::string_view expected, std::string_view applied) {
    return std::string(var_name) + "=" + std::string(value) + " is not " + std::string(expected) + ": using " +
           std::string(applied);
}

inline bool env_bool(std::string_view var_name, bool unset_value, bool invalid_value, const WarnFn& warn = {}) {
    const char* value = get_setting(var_name);
    if (value == nullptr) {
        return unset_value;
    }
    if (const auto parsed = parse_bool(value)) {
        return *parsed;
    }
    if (warn) {
        warn(invalid_setting_message(var_name, value, "a boolean (1/0, true/false, yes/no, on/off)",
                                     invalid_value ? "on" : "off"));
    }
    return invalid_value;
}

// Choice among named values (matched in any case). The table is {text, value} in the order shown in the warning.
template <typename T>
T env_enum(std::string_view var_name, const std::vector<std::pair<std::string, T>>& choices, T unset_value,
           T invalid_value, const WarnFn& warn = {}) {
    const char* value = get_setting(var_name);
    if (value == nullptr) {
        return unset_value;
    }
    const std::string lower = to_lower(value);
    for (const auto& choice : choices) {
        if (lower == to_lower(choice.first)) {
            return choice.second;
        }
    }
    if (warn) {
        std::string expected = "one of";
        std::string applied = "the default";
        for (const auto& choice : choices) {
            expected += " " + choice.first;
            if (choice.second == invalid_value) {
                applied = choice.first;
            }
        }
        warn(invalid_setting_message(var_name, value, expected, applied));
    }
    return invalid_value;
}

// UDA_PLUGIN_FAIL_ON_LOAD: a plugin that cannot be loaded is an error for the request that needs it. Off when unset,
// empty or false (0, false, no, off); on when true, and on for any other text, with a warning: a strictness switch
// fails strict.
inline bool plugin_fail_on_load(const WarnFn& warn = {}) {
    return env_bool("UDA_PLUGIN_FAIL_ON_LOAD", false, true, warn);
}

} // namespace
