#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <string_view>


enum class TlsMode {
    Off,
    ServerOnly,
    Mutual,
};

enum class PeerCertPolicy {
    NotRequired,
    Required,
};

inline std::string normalise_tls_mode(std::string_view mode)
{
    std::string value(mode);
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

// Parse a TLS mode string. An unrecognised value yields Off; whether the value was valid
// in the first place is answered by isValidTlsModeEnv, and reported by the boundary.
//
// This deliberately does not touch the UDA error stack. It is policy code — the layer
// that decides what a string means — and pushing an error from here would report a
// problem at a point that cannot also decide what to do about it. The boundary functions
// (startUdaServerSSL, initUdaClientSSL) do both, together.
inline TlsMode parseTlsMode(const char* value) noexcept
{
    const std::string mode = normalise_tls_mode(value == nullptr ? "" : value);
    if (mode == "off") {
        return TlsMode::Off;
    }
    if (mode == "server") {
        return TlsMode::ServerOnly;
    }
    if (mode == "mutual") {
        return TlsMode::Mutual;
    }
    return TlsMode::Off;
}

inline bool isTlsModeSet(const char* var_name)
{
    return std::getenv(var_name) != nullptr;
}

inline TlsMode getTlsMode(const char* mode_var, const char* legacy_auth_var)
{
    if (const char* mode = std::getenv(mode_var)) {
        return parseTlsMode(mode);
    }

    const char* legacy = std::getenv(legacy_auth_var);
    const std::string legacy_value = legacy == nullptr ? "" : normalise_tls_mode(legacy);
    if (legacy_value == "1" || legacy_value == "true" || legacy_value == "yes" || legacy_value == "on") {
        return TlsMode::Mutual;
    }

    return TlsMode::Off;
}

// The variable that decided the TLS mode, by getTlsMode's precedence: the mode variable when
// it is set, otherwise the legacy flag. For naming it in messages.
inline const char* tlsModeSourceVar(const char* mode_var, const char* legacy_auth_var)
{
    return std::getenv(mode_var) != nullptr ? mode_var : legacy_auth_var;
}

inline TlsMode getServerTlsMode()
{
    return getTlsMode("UDA_SERVER_TLS_MODE", "UDA_SERVER_SSL_AUTHENTICATE");
}

inline TlsMode getClientTlsMode()
{
    return getTlsMode("UDA_CLIENT_TLS_MODE", "UDA_CLIENT_SSL_AUTHENTICATE");
}

inline const char* tlsModeStr(TlsMode mode)
{
    switch (mode) {
        case TlsMode::Off:        return "off";
        case TlsMode::ServerOnly: return "server-only";
        case TlsMode::Mutual:     return "mutual";
    }
    return "unknown";
}

// The message a boundary should report when isValidTlsModeEnv says no. Naming the
// offending value is the whole point of the diagnostic.
inline std::string tlsModeErrorMessage(const char* var_name)
{
    const char* value = std::getenv(var_name);
    return std::string("Invalid ") + var_name + " value '" + (value == nullptr ? "" : value)
         + "'; expected off, server, or mutual";
}

inline bool isValidTlsModeEnv(const char* var_name)
{
    const char* value = std::getenv(var_name);
    if (value == nullptr) {
        return true;
    }

    const std::string mode = normalise_tls_mode(value);
    return mode == "off" || mode == "server" || mode == "mutual";
}


// UDA_CLIENT_TLS_VERIFY_HOSTNAME: default enabled (1).
// Disable with =0 to skip hostname verification (logs a warning).
inline bool clientTlsVerifyHostname()
{
    const char* v = std::getenv("UDA_CLIENT_TLS_VERIFY_HOSTNAME");
    if (!v) return true; // secure default
    const std::string s = normalise_tls_mode(v);
    return s != "0" && s != "false" && s != "no" && s != "off";
}
