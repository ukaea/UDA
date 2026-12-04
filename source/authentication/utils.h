#pragma once

#include <string>
#include <openssl/asn1.h>
#include <openssl/opensslv.h>
#include <openssl/ssl.h>

#define X509_STRING_SIZE 256

std::string to_string(const ASN1_TIME* time);

namespace uda {
namespace authentication {

// The SSL_get_error() code's name, for logs and error messages.
const char* ssl_error_name(int err);

// Logs and clears every entry on this thread's OpenSSL error queue.
void log_openssl_errors();

// Loads the trusted CA certificates. Throws AuthError (TlsConfigInvalid) when the path is
// empty — naming env_var, the setting that supplies it — or cannot be loaded.
void load_ca_certificates(SSL_CTX* ctx, const std::string& path, const char* env_var);

} // namespace authentication
} // namespace uda

// SSL_get_peer_certificate is deprecated in OpenSSL 3.0 in favour of SSL_get1_peer_certificate, which does
// not exist before 3.0 (Rocky 8 ships 1.1.1). Both return a new reference the caller must X509_free.
inline X509* uda_get_peer_certificate(const SSL* ssl)
{
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    return SSL_get1_peer_certificate(ssl);
#else
    return SSL_get_peer_certificate(ssl);
#endif
}
