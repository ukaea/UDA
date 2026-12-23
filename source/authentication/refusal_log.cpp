#include "refusal_log.h"

#if (defined(SSLAUTHENTICATION) || defined(OIDCAUTHENTICATION)) && !defined(FATCLIENT)

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>

#include <nlohmann/json.hpp>

#include <logging/logging.h>

#ifndef _WIN32
#  include <arpa/inet.h>
#  include <fcntl.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <sys/time.h>
#  include <unistd.h>
#else
#  include <process.h>
#  include <winsock2.h>
#  include <ws2tcpip.h>
#endif

namespace uda { namespace authentication {

// ---------------------------------------------------------------------------
// Log file state.
//
// A file descriptor rather than a FILE*, so that each record goes out as one
// write(2) on an O_APPEND descriptor. That is what makes concurrent appends from
// independent server processes safe: the kernel serialises the seek-to-end and the
// write, and a single sub-PIPE_BUF write cannot be split by another process's write.

static int        g_fd = -1;
static std::mutex g_mutex;

void open_refusal_log(const char* logdir)
{
    if (logdir == nullptr || logdir[0] == '\0') {
        return;
    }
    const std::string path = std::string(logdir) + "refused_requests.log";

    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_fd >= 0) {
        close(g_fd);
    }
    // O_CLOEXEC: no helper the server execs may inherit the audit trail's descriptor.
    // Always O_APPEND: this is an audit trail, and the server forks per connection.
    // Opening it for truncation would let each new connection erase its predecessors.
    g_fd = open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0640);
    // Capture the reason now: anything called below (UDA_LOG included) may overwrite errno.
    std::string reason = g_fd < 0 ? strerror(errno) : "";

    // The server only creates the log directory when access logging is on, but this
    // audit log is meant to be written whatever UDA_LOG says. Create the directory
    // ourselves rather than silently recording nothing.
    if (g_fd < 0 && errno == ENOENT) {
        std::error_code ec;
        std::filesystem::create_directories(logdir, ec);
        if (ec) {
            reason = "cannot create directory: " + ec.message();
        } else {
            g_fd = open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0640);
            if (g_fd < 0) {
                reason = strerror(errno);
            }
        }
    }
    if (g_fd < 0) {
        UDA_LOG(UDA_LOG_ERROR,
            "Cannot open %s (%s); refused connections will not be recorded\n",
            path.c_str(), reason.c_str());
    }
}

void close_refusal_log()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_fd >= 0) {
        close(g_fd);
        g_fd = -1;
    }
}

// ---------------------------------------------------------------------------
// Peer info extraction

PeerInfo get_peer_info(int fd) noexcept
{
    PeerInfo pi;
#ifndef _WIN32
    struct sockaddr_storage addr = {};
    socklen_t addrlen = sizeof(addr);
    if (getpeername(fd, reinterpret_cast<struct sockaddr*>(&addr), &addrlen) != 0) {
        return pi;
    }
    char buf[INET6_ADDRSTRLEN] = {};
    if (addr.ss_family == AF_INET) {
        auto* a4 = reinterpret_cast<struct sockaddr_in*>(&addr);
        inet_ntop(AF_INET, &a4->sin_addr, buf, sizeof(buf));
        pi.port = static_cast<int>(ntohs(a4->sin_port));
    } else if (addr.ss_family == AF_INET6) {
        auto* a6 = reinterpret_cast<struct sockaddr_in6*>(&addr);
        inet_ntop(AF_INET6, &a6->sin6_addr, buf, sizeof(buf));
        pi.port = static_cast<int>(ntohs(a6->sin6_port));
    }
    pi.ip = buf;
#else
    (void)fd;
#endif
    return pi;
}

// ---------------------------------------------------------------------------
// Stable string conversions — these are the wire vocabulary. Changing a spelling
// here breaks downstream SIEM rules; add new values rather than renaming old ones.

const char* stage_str(RefusalStage s) noexcept
{
    switch (s) {
        case RefusalStage::TlsConfig:    return "tls_config";
        case RefusalStage::TlsHandshake: return "tls_handshake";
        case RefusalStage::ClientBlock:  return "client_block";
        case RefusalStage::OidcAuth:     return "oidc_auth";
        case RefusalStage::Protocol:     return "protocol";
        case RefusalStage::ServerBlock:  return "server_block";
    }
    return "unknown";
}

const char* reason_code_str(RefusalReason r) noexcept
{
    switch (r) {
        case RefusalReason::TlsServerCertConfigError: return "TLS_SERVER_CERT_CONFIG_ERROR";
        case RefusalReason::TlsCrlLoadFailed:         return "TLS_CRL_LOAD_FAILED";
        case RefusalReason::TlsClientCertExpired:     return "TLS_CLIENT_CERT_EXPIRED";
        case RefusalReason::TlsClientCertNotYetValid: return "TLS_CLIENT_CERT_NOT_YET_VALID";
        case RefusalReason::TlsClientCertUntrusted:   return "TLS_CLIENT_CERT_UNTRUSTED";
        case RefusalReason::TlsClientCertRevoked:     return "TLS_CLIENT_CERT_REVOKED";
        case RefusalReason::TlsClientCertMissing:     return "TLS_CLIENT_CERT_MISSING";
        case RefusalReason::TlsHandshakeFailed:       return "TLS_HANDSHAKE_FAILED";
        case RefusalReason::OidcTokenMissing:         return "OIDC_TOKEN_MISSING";
        case RefusalReason::OidcTokenExpired:         return "OIDC_TOKEN_EXPIRED";
        case RefusalReason::OidcTokenInvalid:return "OIDC_TOKEN_INVALID";
        case RefusalReason::OidcTokenBadIssuer:       return "OIDC_TOKEN_BAD_ISSUER";
        case RefusalReason::OidcTokenBadAudience:     return "OIDC_TOKEN_BAD_AUDIENCE";
        case RefusalReason::OidcClaimPolicyFailed:    return "OIDC_CLAIM_POLICY_FAILED";
        case RefusalReason::OidcConfigInvalid:        return "OIDC_CONFIG_INVALID";
        case RefusalReason::OidcDiscoveryFailed:      return "OIDC_DISCOVERY_FAILED";
        case RefusalReason::OidcJwksFetchFailed:      return "OIDC_JWKS_FETCH_FAILED";
        case RefusalReason::OidcIdpUnreachable:       return "OIDC_IDP_UNREACHABLE";
        case RefusalReason::OidcTokenWithoutTls:      return "OIDC_TOKEN_WITHOUT_TLS";
        case RefusalReason::ClientProtocolTooOld:     return "CLIENT_PROTOCOL_TOO_OLD";
        case RefusalReason::ClientBlockMalformed:     return "CLIENT_BLOCK_MALFORMED";
        case RefusalReason::HandshakeTimeout:         return "HANDSHAKE_TIMEOUT";
    }
    return "UNKNOWN";
}

std::string client_message(RefusalReason r)
{
    const char* text = "Authentication failed";
    switch (r) {
        case RefusalReason::OidcTokenMissing:
            text = "No bearer token provided; set UDA_AUTH_TOKEN";
            break;
        case RefusalReason::OidcTokenExpired:
            text = "Bearer token has expired";
            break;
        case RefusalReason::OidcTokenBadIssuer:
            text = "Bearer token issuer is not trusted by this server";
            break;
        case RefusalReason::OidcTokenBadAudience:
            text = "Bearer token audience is not accepted by this server";
            break;
        case RefusalReason::OidcTokenInvalid:
            text = "Bearer token is invalid";
            break;
        case RefusalReason::OidcClaimPolicyFailed:
            text = "Bearer token does not satisfy this server's access policy";
            break;
        case RefusalReason::OidcDiscoveryFailed:
        case RefusalReason::OidcJwksFetchFailed:
        case RefusalReason::OidcIdpUnreachable:
            text = "Server could not verify the token with its identity provider; try later or contact the "
                   "administrator";
            break;
        case RefusalReason::OidcConfigInvalid:
            text = "Server authentication is misconfigured; contact the administrator";
            break;
        case RefusalReason::OidcTokenWithoutTls:
            text = "Bearer token refused: the connection is not encrypted; the server administrator must enable TLS";
            break;
        case RefusalReason::ClientProtocolTooOld:
            text = "OIDC authentication requires UDA client protocol version 11 or later; upgrade the UDA client "
                   "library";
            break;
        default:
            break;
    }
    return std::string(text) + " [reason=" + reason_code_str(r) + "]";
}

// One table gives the token_error tag of every reason, so a caller cannot pair a reason
// with a tag that disagrees with it. The tags are part of the documented log schema.
const char* token_error_str(RefusalReason r) noexcept
{
    switch (r) {
        case RefusalReason::OidcTokenMissing:
        case RefusalReason::ClientProtocolTooOld:     return "missing";
        case RefusalReason::OidcTokenExpired:         return "expired";
        case RefusalReason::OidcTokenBadIssuer:       return "bad_issuer";
        case RefusalReason::OidcTokenBadAudience:     return "bad_audience";
        case RefusalReason::OidcClaimPolicyFailed:    return "claim_policy";
        case RefusalReason::OidcConfigInvalid:
        case RefusalReason::OidcDiscoveryFailed:
        case RefusalReason::OidcJwksFetchFailed:
        case RefusalReason::OidcTokenWithoutTls:      return "config";
        case RefusalReason::OidcIdpUnreachable:       return "idp_unreachable";
        case RefusalReason::OidcTokenInvalid:         return "invalid";
        case RefusalReason::TlsServerCertConfigError:
        case RefusalReason::TlsCrlLoadFailed:
        case RefusalReason::TlsClientCertExpired:
        case RefusalReason::TlsClientCertNotYetValid:
        case RefusalReason::TlsClientCertUntrusted:
        case RefusalReason::TlsClientCertRevoked:
        case RefusalReason::TlsClientCertMissing:
        case RefusalReason::TlsHandshakeFailed:
        case RefusalReason::ClientBlockMalformed:
        case RefusalReason::HandshakeTimeout:         return "";
    }
    return "";
}

// ---------------------------------------------------------------------------
// Record serialisation

namespace {

// ordered_json, not json: the field order below is part of the log's readability
// contract, and nlohmann's default json object sorts keys alphabetically.
using ordered_json = nlohmann::ordered_json;

// Optional-field helpers. Empty strings and sentinel numbers are omitted entirely
// rather than emitted as "" or 0, so a record carries only the fields that apply
// to its stage.
void put(ordered_json& j, const char* key, const std::string& val)
{
    if (!val.empty()) {
        j[key] = val;
    }
}

void put_if(ordered_json& j, const char* key, long val, long sentinel = 0)
{
    if (val != sentinel) {
        j[key] = val;
    }
}

// Note: this server does not run on Windows, so the POSIX-only timestamp path is
// the only one that matters. gmtime() rather than gmtime_r() is safe here because
// the server is fork-per-connection and single-threaded.
std::string iso8601_utc_ms()
{
#ifndef _WIN32
    struct timeval tv = {};
    gettimeofday(&tv, nullptr);
    struct tm* tm_info = gmtime(&tv.tv_sec);
    char tbuf[28] = {};
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%dT%H:%M:%S", tm_info);
    char full[36];
    snprintf(full, sizeof(full), "%s.%03dZ", tbuf, static_cast<int>(tv.tv_usec / 1000));
    return full;
#else
    return "unknown";
#endif
}

long current_pid()
{
#ifndef _WIN32
    return static_cast<long>(getpid());
#else
    return static_cast<long>(_getpid());
#endif
}

} // anonymous namespace

std::string format_refusal_record(const RefusalRecord& rec)
{
    ordered_json j;

    j["ts"]          = iso8601_utc_ms();
    j["event"]       = "refused_request";
    j["stage"]       = stage_str(rec.stage);
    j["outcome"]     = "refused";
    j["reason_code"] = reason_code_str(rec.reason);
    put_if(j, "uda_error_code", rec.uda_error_code);
    put(j, "message", rec.message);
    put(j, "peer_ip", rec.peer.ip);
    put_if(j, "peer_port", rec.peer.port);
    j["server_pid"] = current_pid();

    // Common client fields
    put(j, "client_username", rec.client_username);
    put_if(j, "client_version", rec.client_version);

    // TLS fields — only present on TLS stages
    put(j, "tls_mode",    rec.tls.tls_mode);
    put(j, "tls_version", rec.tls.tls_version);
    put(j, "tls_cipher",  rec.tls.tls_cipher);
    put_if(j, "client_cert_verify_result", rec.tls.client_cert_verify_result, /* sentinel= */ -1);
    put(j, "client_cert_subject",            rec.tls.client_cert_subject);
    put(j, "client_cert_issuer",             rec.tls.client_cert_issuer);
    put(j, "client_cert_serial",             rec.tls.client_cert_serial);
    put(j, "client_cert_not_before",         rec.tls.client_cert_not_before);
    put(j, "client_cert_not_after",          rec.tls.client_cert_not_after);
    put(j, "client_cert_fingerprint_sha256", rec.tls.client_cert_fingerprint_sha256);

    // OIDC fields — only present on OidcAuth stage
    put(j, "token_error",     token_error_str(rec.reason));
    put(j, "oidc_issuer",     rec.oidc_issuer);
    put(j, "oidc_sub",        rec.oidc_sub);

    // Protocol / client block detail
    put(j, "decode_error", rec.decode_error);

    // Several fields carry client-controlled bytes (username, messages, cert subjects)
    // that need not be valid UTF-8. Replace bad sequences rather than letting dump()
    // throw: the record must still be written, and the server must not die over it.
    return j.dump(-1, ' ', false, ordered_json::error_handler_t::replace);
}

// ---------------------------------------------------------------------------
// Record writer

void record_refused_request(const RefusalRecord& rec) noexcept
{
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_fd < 0) {
        return;
    }

    std::string line;
    try {
        line = format_refusal_record(rec);
        line += '\n';
    } catch (...) {
        return; // the audit log must never take the server down
    }

    // One write, newline included — see the note on g_fd.
    const char* p    = line.c_str();
    size_t      left = line.size();
    while (left > 0) {
        const ssize_t n = write(g_fd, p, left);
        if (n <= 0) {
            if (errno == EINTR) {
                continue;
            }
            return; // the audit log must never take the server down
        }
        p    += n;
        left -= static_cast<size_t>(n);
    }
}

}} // namespace uda::authentication

#endif // (SSLAUTHENTICATION || OIDCAUTHENTICATION) && !FATCLIENT
