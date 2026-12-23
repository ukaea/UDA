#include "utils.h"

#include "auth_error.h"
#include "auth_log.h"

#include <openssl/bio.h>
#include <openssl/asn1.h>
#include <openssl/err.h>

std::string to_string(const ASN1_TIME* asn1_time)
{
    // A null time has nothing to print (ASN1_TIME_print would dereference it)
    if (asn1_time == nullptr) {
        return {};
    }

    BIO* b = BIO_new(BIO_s_mem());
    if (b == nullptr) {
        return {};
    }

    std::string text;
    if (ASN1_TIME_print(b, asn1_time)) {
        char work[X509_STRING_SIZE];
        // BIO_read returns 0 or -1 when nothing was written: no text, and no index of work[count] to write
        const int count = BIO_read(b, work, X509_STRING_SIZE - 1);
        if (count > 0) {
            text.assign(work, static_cast<size_t>(count));
        }
    }
    BIO_free(b);

    return text;
}

namespace uda {
namespace authentication {

const char* ssl_error_name(int err)
{
    switch (err) {
        case SSL_ERROR_NONE:             return "SSL_ERROR_NONE";
        case SSL_ERROR_ZERO_RETURN:      return "SSL_ERROR_ZERO_RETURN";
        case SSL_ERROR_WANT_READ:        return "SSL_ERROR_WANT_READ";
        case SSL_ERROR_WANT_WRITE:       return "SSL_ERROR_WANT_WRITE";
        case SSL_ERROR_WANT_CONNECT:     return "SSL_ERROR_WANT_CONNECT";
        case SSL_ERROR_WANT_ACCEPT:      return "SSL_ERROR_WANT_ACCEPT";
        case SSL_ERROR_WANT_X509_LOOKUP: return "SSL_ERROR_WANT_X509_LOOKUP";
        case SSL_ERROR_SYSCALL:          return "SSL_ERROR_SYSCALL";
        case SSL_ERROR_SSL:              return "SSL_ERROR_SSL";
        default:                         return "SSL_ERROR_UNKNOWN";
    }
}

void log_openssl_errors()
{
    char detail[256];
    unsigned long ossl_err;
    while ((ossl_err = ERR_get_error()) != 0) {
        ERR_error_string_n(ossl_err, detail, sizeof(detail));
        AUTH_LOG(UDA_LOG_ERROR, "Auth: TLS error detail: %s\n", detail);
    }
}

void load_ca_certificates(SSL_CTX* ctx, const std::string& path, const char* env_var)
{
    if (path.empty()) {
        throw AuthError(AuthErrorCode::TlsConfigInvalid,
            std::string("No CA certificate path; set ") + env_var);
    }
    AUTH_LOG(UDA_LOG_DEBUG, "Auth: CA certificates: %s\n", path.c_str());
    if (SSL_CTX_load_verify_locations(ctx, path.c_str(), nullptr) < 1) {
        throw AuthError(AuthErrorCode::TlsConfigInvalid,
            "Failed to load CA certificates from: " + path);
    }
}

} // namespace authentication
} // namespace uda
