#include "oidc_config.h"

#include "auth_error.h"
#include "claim_policy.h"
#include "string_utils.h"

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include <toml++/toml.hpp>

#include <common/uda_env_options.hpp>

namespace uda {
namespace authentication {

namespace {

// The environment variables that describe a provider. Any of these alongside
// UDA_SERVER_AUTH_CONFIG is a conflict.
constexpr const char* PROVIDER_ENV_VARS[] = {
    "UDA_SERVER_OIDC_ISSUER",
    "UDA_SERVER_OIDC_CLIENT_ID",
    "UDA_SERVER_OIDC_AUDIENCE",
    "UDA_SERVER_OIDC_JWKS_URI",
    "UDA_SERVER_OIDC_ALLOWED_ALGS",
    "UDA_SERVER_OIDC_REQUIRED_CLAIMS",
    "UDA_SERVER_OIDC_VERIFY_ISSUER",
    "UDA_SERVER_OIDC_VERIFY_AUDIENCE",
    "UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS",
    "UDA_SERVER_OIDC_ALLOW_NO_EXP",
    "UDA_SERVER_OIDC_POLICY",
    "UDA_SERVER_KEYCLOAK_REALM",
    "UDA_SERVER_KEYCLOAK_CLIENT_ID",
};

// ---------------------------------------------------------------------------------------
// TOML reading. Every helper reports problems as AuthError(ConfigInvalid) naming the file,
// the location and the key, because the person reading the error is editing that file.

[[noreturn]] void config_error(const std::string& where, const std::string& what)
{
    throw AuthError(AuthErrorCode::ConfigInvalid, where + ": " + what);
}

std::string located(const std::string& source, const toml::node& node)
{
    const auto& begin = node.source().begin;
    if (!begin) {
        return source;
    }
    return source + ":" + std::to_string(begin.line) + ":" + std::to_string(begin.column);
}

// A typo in a security setting must not be silently ignored: "requried_claims" would
// otherwise leave a provider with no claim policy at all.
void reject_unknown_keys(const toml::table& table, std::initializer_list<std::string_view> allowed,
                         const std::string& where)
{
    for (const auto& [key, value] : table) {
        bool known = false;
        for (const auto name : allowed) {
            if (key.str() == name) {
                known = true;
                break;
            }
        }
        if (!known) {
            std::string list;
            for (const auto name : allowed) {
                list += (list.empty() ? "" : ", ") + std::string(name);
            }
            config_error(where, "unknown key '" + std::string(key.str()) + "' (expected one of: " + list + ")");
        }
    }
}

// A clock skew allowance, checked the same way whichever way it was configured.
int checked_clock_skew(long long value, const std::string& where, const std::string& name)
{
    if (value < 0 || value > OidcConfig::MAX_CLOCK_SKEW_SECONDS) {
        config_error(where, "'" + name + "' must be between 0 and "
                            + std::to_string(OidcConfig::MAX_CLOCK_SKEW_SECONDS));
    }
    return static_cast<int>(value);
}

std::optional<std::string> get_string(const toml::table& table, std::string_view key, const std::string& where)
{
    const toml::node* node = table.get(key);
    if (node == nullptr) {
        return std::nullopt;
    }
    const auto* value = node->as_string();
    if (value == nullptr) {
        config_error(where, "'" + std::string(key) + "' must be a string");
    }
    return value->get();
}

std::optional<bool> get_bool(const toml::table& table, std::string_view key, const std::string& where)
{
    const toml::node* node = table.get(key);
    if (node == nullptr) {
        return std::nullopt;
    }
    const auto* value = node->as_boolean();
    if (value == nullptr) {
        config_error(where, "'" + std::string(key) + "' must be true or false");
    }
    return value->get();
}

std::optional<std::int64_t> get_integer(const toml::table& table, std::string_view key, const std::string& where)
{
    const toml::node* node = table.get(key);
    if (node == nullptr) {
        return std::nullopt;
    }
    const auto* value = node->as_integer();
    if (value == nullptr) {
        config_error(where, "'" + std::string(key) + "' must be an integer");
    }
    return value->get();
}

// An array of strings. With `allow_single`, a lone string is accepted as a one-element list.
std::optional<std::vector<std::string>> get_string_list(const toml::table& table, std::string_view key,
                                                        const std::string& where, bool allow_single)
{
    const toml::node* node = table.get(key);
    if (node == nullptr) {
        return std::nullopt;
    }
    if (allow_single && node->is_string()) {
        return std::vector<std::string>{node->as_string()->get()};
    }
    const auto* array = node->as_array();
    if (array == nullptr) {
        config_error(where, "'" + std::string(key) + "' must be an array of strings");
    }
    std::vector<std::string> result;
    for (const auto& element : *array) {
        const auto* value = element.as_string();
        if (value == nullptr) {
            config_error(where, "'" + std::string(key) + "' must contain only strings");
        }
        result.push_back(value->get());
    }
    return result;
}

OidcConfig provider_from_toml(const toml::table& table, const std::string& where)
{
    reject_unknown_keys(table,
        {"name", "issuer", "audience", "jwks_uri", "ca_bundle", "allowed_algs", "required_claims",
         "verify_issuer", "verify_audience", "clock_skew_seconds", "allow_no_exp", "policy"},
        where);

    OidcConfig cfg;

    cfg.issuer = trim(get_string(table, "issuer", where).value_or(""));
    if (cfg.issuer.empty()) {
        config_error(where, "'issuer' is required");
    }
    cfg.name     = trim(get_string(table, "name", where).value_or(cfg.issuer));
    cfg.audience = get_string(table, "audience", where).value_or("");
    cfg.jwks_uri = get_string(table, "jwks_uri", where).value_or("");
    cfg.ca_bundle = trim(get_string(table, "ca_bundle", where).value_or(""));

    if (const auto algs = get_string_list(table, "allowed_algs", where, false)) {
        cfg.allowed_algs.clear();
        for (const auto& alg : *algs) {
            if (auto name = trim(alg); !name.empty()) {
                cfg.allowed_algs.push_back(std::move(name));
            }
        }
        if (cfg.allowed_algs.empty()) {
            config_error(where, "'allowed_algs' must name at least one algorithm");
        }
    }

    // One rule per array element, in the same rule syntax as UDA_SERVER_OIDC_REQUIRED_CLAIMS.
    // A single string may hold a whole semicolon-separated spec, as the variable does.
    if (const auto rules = get_string_list(table, "required_claims", where, true)) {
        std::string spec;
        for (const auto& rule : *rules) {
            if (rules->size() > 1 && rule.find(';') != std::string::npos) {
                config_error(where, "'required_claims' takes one rule per array element; "
                                    "found ';' in \"" + rule + "\"");
            }
            if (!trim(rule).empty()) {
                spec += (spec.empty() ? "" : ";") + rule;
            }
        }
        cfg.required_claims = spec;
    }

    cfg.verify_issuer   = get_bool(table, "verify_issuer", where).value_or(true);
    cfg.verify_audience = get_bool(table, "verify_audience", where).value_or(!cfg.audience.empty());
    cfg.allow_no_exp    = get_bool(table, "allow_no_exp", where).value_or(false);

    if (const auto skew = get_integer(table, "clock_skew_seconds", where)) {
        cfg.clock_skew_seconds = checked_clock_skew(*skew, where, "clock_skew_seconds");
    }

    if (const auto policy = get_string(table, "policy", where)) {
        if (*policy == "none") {
            cfg.policy_none = true;
        } else if (*policy != "required") {
            config_error(where, "'policy' must be \"required\" (the default) or \"none\"");
        }
    }

    cfg.validate(where);
    return cfg;
}

} // anonymous namespace

bool OidcConfig::has_required_claims() const
{
    try {
        return !ClaimPolicy::parse(required_claims).empty();
    } catch (const std::exception&) {
        return true;
    }
}

void OidcConfig::validate(const std::string& where) const
{
    if (issuer.empty() && jwks_uri.empty()) {
        config_error(where, "no issuer is configured: set the issuer (UDA_SERVER_OIDC_ISSUER, "
                            "or 'issuer' in the auth config file)");
    }
    if (!policy_none && !has_claim_policy()) {
        config_error(where,
            "no claim policy: set an audience (with audience verification on) or required "
            "claims. A client id alone is not a policy. To accept any valid token from this "
            "issuer, set the policy to none (UDA_SERVER_OIDC_POLICY=none, or policy = \"none\" "
            "in the auth config file); testing only");
    }
    validate_ca_bundle(where);
    try {
        (void)ClaimPolicy::parse(required_claims);
    } catch (const std::exception& e) {
        config_error(where, std::string("'required_claims' (UDA_SERVER_OIDC_REQUIRED_CLAIMS): ") + e.what());
    }
}

void OidcConfig::validate_ca_bundle(const std::string& where) const
{
    if (ca_bundle.empty()) {
        return;
    }
    struct stat info {};
    if (stat(ca_bundle.c_str(), &info) != 0 || !S_ISREG(info.st_mode) || access(ca_bundle.c_str(), R_OK) != 0) {
        config_error(where, "'ca_bundle' (UDA_SERVER_OIDC_CA_BUNDLE) is not a readable file: '" + ca_bundle + "'");
    }
}

OidcConfig OidcConfig::from_env()
{
    OidcConfig cfg;

    // Issuer: prefer new var, fall back to Keycloak realm alias
    if (const char* v = getenv("UDA_SERVER_OIDC_ISSUER")) {
        cfg.issuer = v;
    } else if (const char* v = getenv("UDA_SERVER_KEYCLOAK_REALM")) {
        cfg.issuer = v;
        cfg.legacy_keycloak_config = true;
    }

    // Client ID: prefer new var, fall back to Keycloak client ID alias
    if (const char* v = getenv("UDA_SERVER_OIDC_CLIENT_ID")) {
        cfg.client_id = v;
    } else if (const char* v = getenv("UDA_SERVER_KEYCLOAK_CLIENT_ID")) {
        cfg.client_id = v;
        cfg.legacy_keycloak_config = true;
    }

    if (const char* v = getenv("UDA_SERVER_OIDC_AUDIENCE")) {
        cfg.audience = v;
    }

    if (const char* v = getenv("UDA_SERVER_OIDC_JWKS_URI")) {
        cfg.jwks_uri = v;
    }

    if (const char* v = getenv("UDA_SERVER_OIDC_CA_BUNDLE")) {
        cfg.ca_bundle = trim(v);
    }

    // A comma-separated list of algorithm names is the one list the environment carries. A
    // list of providers it does not: that needs the TOML file.
    if (const char* v = getenv("UDA_SERVER_OIDC_ALLOWED_ALGS")) {
        cfg.allowed_algs = split_list(v);
    }
    if (cfg.allowed_algs.empty()) {
        cfg.allowed_algs = {"RS256"};
    }

    cfg.verify_issuer   = uda::common::env_config::evaluate_bool_param("UDA_SERVER_OIDC_VERIFY_ISSUER", true);
    cfg.verify_audience = uda::common::env_config::evaluate_bool_param("UDA_SERVER_OIDC_VERIFY_AUDIENCE", !cfg.audience.empty());
    cfg.allow_no_exp    = uda::common::env_config::evaluate_bool_param("UDA_SERVER_OIDC_ALLOW_NO_EXP", false);

    if (const char* v = getenv("UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS")) {
        char* end = nullptr;
        errno = 0;
        const long long skew = std::strtoll(v, &end, 10);
        if (end == v || *end != '\0' || errno == ERANGE) {
            config_error("environment", "'UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS' must be an integer, not '"
                                        + std::string(v) + "'");
        }
        cfg.clock_skew_seconds = checked_clock_skew(skew, "environment", "UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS");
    }

    if (const char* v = getenv("UDA_SERVER_OIDC_REQUIRED_CLAIMS")) {
        cfg.required_claims = v;
    }

    if (const char* v = getenv("UDA_SERVER_OIDC_POLICY")) {
        const std::string policy = v;
        if (policy == "none") {
            cfg.policy_none = true;
        } else if (!policy.empty() && policy != "required") {
            config_error("environment", "'UDA_SERVER_OIDC_POLICY' must be \"required\" (the default) or "
                                        "\"none\", not '" + policy + "'");
        }
    }

    cfg.name = !cfg.issuer.empty() ? cfg.issuer : cfg.jwks_uri;

    return cfg;
}

AuthConfig AuthConfig::load()
{
    const char* path = getenv("UDA_SERVER_AUTH_CONFIG");
    if (path == nullptr || path[0] == '\0') {
        AuthConfig config;
        config.source = "environment";
        config.providers.push_back(OidcConfig::from_env());
        config.providers.back().validate(config.source);
        return config;
    }

    std::string conflicts;
    for (const char* var : PROVIDER_ENV_VARS) {
        if (getenv(var) != nullptr) {
            conflicts += (conflicts.empty() ? "" : ", ") + std::string(var);
        }
    }
    if (!conflicts.empty()) {
        throw AuthError(AuthErrorCode::ConfigInvalid,
            std::string("UDA_SERVER_AUTH_CONFIG is set (") + path + "), and so is " + conflicts +
            ". Providers are configured either in the file or in the environment, not both; "
            "move these settings into the file or unset them.");
    }

    // The variable is a process-wide default under the file: a provider's own ca_bundle wins
    AuthConfig config = from_toml_file(path);
    if (const char* v = getenv("UDA_SERVER_OIDC_CA_BUNDLE"); v != nullptr && trim(v) != "") {
        for (auto& provider : config.providers) {
            if (provider.ca_bundle.empty()) {
                provider.ca_bundle = trim(v);
                provider.validate_ca_bundle(config.source);
            }
        }
    }
    return config;
}

AuthConfig AuthConfig::from_toml_file(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw AuthError(AuthErrorCode::ConfigInvalid, "Cannot read auth config file '" + path + "'");
    }
    std::ostringstream text;
    text << in.rdbuf();
    return from_toml(text.str(), path);
}

AuthConfig AuthConfig::from_toml(const std::string& text, const std::string& source)
{
    toml::table root;
    try {
        root = toml::parse(text, source);
    } catch (const toml::parse_error& e) {
        const auto& begin = e.source().begin;
        config_error(source + (begin ? ":" + std::to_string(begin.line) + ":" + std::to_string(begin.column) : ""),
                     std::string(e.description()));
    }

    reject_unknown_keys(root, {"oidc"}, source);
    const toml::node* oidc_node = root.get("oidc");
    if (oidc_node == nullptr || !oidc_node->is_table()) {
        config_error(source, "an [oidc] section with at least one [[oidc.provider]] is required");
    }
    const toml::table& oidc = *oidc_node->as_table();
    reject_unknown_keys(oidc, {"provider"}, located(source, oidc));

    const toml::node* provider_node = oidc.get("provider");
    const toml::array* provider_list = provider_node ? provider_node->as_array() : nullptr;
    if (provider_list == nullptr || provider_list->empty()) {
        config_error(located(source, oidc), "at least one [[oidc.provider]] is required");
    }

    AuthConfig config;
    config.source = source;
    for (std::size_t i = 0; i < provider_list->size(); ++i) {
        const toml::node& node = *provider_list->get(i);
        const std::string where = located(source, node) + ": oidc.provider[" + std::to_string(i) + "]";
        const toml::table* table = node.as_table();
        if (table == nullptr) {
            config_error(where, "each provider must be a table ([[oidc.provider]])");
        }
        config.providers.push_back(provider_from_toml(*table, where));
    }

    // A token is matched to its provider by the issuer it names, so with more than one
    // provider the issuers must be distinct and every one of them must be verified.
    std::set<std::string> names;
    std::set<std::string> issuers;
    for (const auto& provider : config.providers) {
        const std::string where = source + ": provider '" + provider.name + "'";
        if (!names.insert(provider.name).second) {
            config_error(where, "duplicate provider name");
        }
        if (!issuers.insert(provider.issuer).second) {
            config_error(where, "duplicate issuer '" + provider.issuer + "'");
        }
        if (config.providers.size() > 1 && !provider.verify_issuer) {
            config_error(where, "verify_issuer = false is only allowed when there is a single provider: "
                                "a token is matched to its provider by its issuer");
        }
    }

    return config;
}

} // namespace authentication
} // namespace uda
