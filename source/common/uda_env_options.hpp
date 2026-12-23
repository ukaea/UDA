#pragma once

#include <charconv>
#include <cstdlib>
#include <string>
#include <string_view>
#include <algorithm>
#include <cctype>
#include <vector>
#include <optional>
#include <functional>
#include <mutex>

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

// A whole number from min_value to max_value, and nothing else in the text. An unset or empty value is the default,
// silently; so is any other text, with a warning.
inline int env_int(std::string_view var_name, int default_value, int min_value, int max_value, const WarnFn& warn = {}) {
    const char* value = get_setting(var_name);
    if (value == nullptr) {
        return default_value;
    }
    const std::string_view text(value);
    int parsed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (error == std::errc() && end == text.data() + text.size() && parsed >= min_value && parsed <= max_value) {
        return parsed;
    }
    if (warn) {
        warn(invalid_setting_message(var_name, value,
                                     "a whole number from " + std::to_string(min_value) + " to " + std::to_string(max_value),
                                     std::to_string(default_value)));
    }
    return default_value;
}

// The existing spelling: an unset, empty or invalid value is the default. One path with env_bool (an invalid value
// warns only where a sink is given, which this form does not).
inline bool evaluate_bool_param(std::string_view var_name, bool default_value=false) {
    return env_bool(var_name, default_value, default_value);
}

// UDA_SERVER_SESSION_ABORT: the server acts on a client's abort. On when unset or empty; any text that is not a boolean
// turns it off, with a warning, since a site that set it meant to have a say.
inline bool session_abort_enabled(const WarnFn& warn = {}) {
    return env_bool("UDA_SERVER_SESSION_ABORT", true, false, warn);
}

// UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS: how long a client has to complete the handshake. There is no value for "no limit":
// 0 is invalid, so a mistake cannot turn the limit off.
inline int handshake_timeout_seconds(const WarnFn& warn = {}) {
    return env_int("UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS", 30, 1, 3600, warn);
}

// UDA_PLUGIN_FAIL_ON_LOAD: a plugin that cannot be loaded is an error for the request that needs it. Off when unset,
// empty or false (0, false, no, off); on when true, and on for any other text, with a warning: a strictness switch
// fails strict. It is read once per process (a server loads many plugin libraries). An invalid value warns once, at the
// first call that has a sink, whichever call read it first. reset_plugin_fail_on_load() makes the next call read it
// again (for tests).
namespace detail {
struct FailOnLoad {
    bool read = false;
    bool value = false;
    std::string invalid_message;    // set when the text was invalid, until a sink has been given it
};
inline std::mutex& fail_on_load_mutex() { static std::mutex mutex; return mutex; }
inline FailOnLoad& fail_on_load_state() { static FailOnLoad state; return state; }
}

inline bool plugin_fail_on_load(const WarnFn& warn = {}) {
    std::lock_guard<std::mutex> lock(detail::fail_on_load_mutex());
    auto& state = detail::fail_on_load_state();
    if (!state.read) {
        state.value = env_bool("UDA_PLUGIN_FAIL_ON_LOAD", false, true,
                               [&state](const std::string& message) { state.invalid_message = message; });
        state.read = true;
    }
    if (warn && !state.invalid_message.empty()) {
        warn(state.invalid_message);
        state.invalid_message.clear();
    }
    return state.value;
}

inline void reset_plugin_fail_on_load() {
    std::lock_guard<std::mutex> lock(detail::fail_on_load_mutex());
    detail::fail_on_load_state() = {};
}

} // namespace
