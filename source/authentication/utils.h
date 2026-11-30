#pragma once

#include <string>
#include <openssl/asn1.h>
#include <openssl/opensslv.h>
#include <openssl/ssl.h>

#define X509_STRING_SIZE 256

std::string to_string(const ASN1_TIME* time);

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
