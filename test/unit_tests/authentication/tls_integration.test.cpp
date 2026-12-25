// TLS integration tests using in-memory OpenSSL BIO pairs.
// Tests perform real TLS handshakes between paired client and server SSL_CTX objects
// without any network — the BIO pair acts as a synchronous in-memory pipe.
//
// To add scenarios requiring specific server cert properties (IP SAN, wildcard, etc.)
// extend generate_server_cert() with the appropriate X509 extension calls.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <iterator>
#include <memory>
#include <set>

#include <arpa/inet.h>
#include <stdexcept>
#include <string>
#include <vector>

#include <openssl/asn1.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#ifndef _WIN32
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <sys/socket.h>

#include <atomic>
#include <thread>

#include "authentication/udaClientSSL.h"
#include "authentication/udaServerSSL.h"
#include "clientserver/udaErrors.h"
#include "clientserver/socketIO.h"
#include "server/createXDRStream.h"
#include "server/handshake_deadline.h"

extern char** environ;
#endif

// -------------------------------------------------------------------------
// In-memory cert/key generation helpers

namespace {

struct TestEvpPkeyDeleter { void operator()(EVP_PKEY* p) const { if (p) EVP_PKEY_free(p); } };
struct X509Deleter    { void operator()(X509* p)     const { if (p) X509_free(p); } };
struct TestSslCtxDeleter  { void operator()(SSL_CTX* p)  const { if (p) SSL_CTX_free(p); } };
struct TestSslDeleter     { void operator()(SSL* p)      const { if (p) SSL_free(p); } };
struct BioDeleter     { void operator()(BIO* p)      const { if (p) BIO_free_all(p); } };

using TestEvpPkeyPtr = std::unique_ptr<EVP_PKEY, TestEvpPkeyDeleter>;
using X509Ptr    = std::unique_ptr<X509,     X509Deleter>;
using TestSslCtxPtr  = std::unique_ptr<SSL_CTX,  TestSslCtxDeleter>;
using TestSslPtr     = std::unique_ptr<SSL,      TestSslDeleter>;
using BioPtr     = std::unique_ptr<BIO,      BioDeleter>;

std::string openssl_last_error()
{
    char buf[256];
    ERR_error_string_n(ERR_get_error(), buf, sizeof(buf));
    return buf;
}

TestEvpPkeyPtr generate_key()
{
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
    EVP_PKEY_keygen_init(ctx);
    EVP_PKEY_CTX_set_rsa_keygen_bits(ctx, 2048);
    EVP_PKEY* pkey = nullptr;
    if (EVP_PKEY_keygen(ctx, &pkey) != 1) {
        EVP_PKEY_CTX_free(ctx);
        throw std::runtime_error("RSA key generation failed: " + openssl_last_error());
    }
    EVP_PKEY_CTX_free(ctx);
    return TestEvpPkeyPtr(pkey);
}

// Build and sign an X509 certificate.
// san_dns: set to a hostname to add a DNS SAN (for server certs).
// san_ip:  set to an IP address string to add an IP SAN.
// valid_days: use negative values to produce an already-expired cert.
X509Ptr make_cert(EVP_PKEY* subject_key,
                  EVP_PKEY* signing_key,
                  X509*     issuer_cert,  // nullptr for self-signed
                  const char* cn,
                  int valid_days     = 365,
                  const char* san_dns = nullptr,
                  const char* san_ip  = nullptr)
{
    X509Ptr cert(X509_new());
    X509_set_version(cert.get(), 2); // X509v3

    // Serial number
    ASN1_INTEGER_set(X509_get_serialNumber(cert.get()),
                     static_cast<long>(std::chrono::system_clock::now()
                         .time_since_epoch().count() & 0x7FFFFFFF));

    // Validity
    if (valid_days >= 0) {
        X509_gmtime_adj(X509_get_notBefore(cert.get()), 0);
        X509_gmtime_adj(X509_get_notAfter(cert.get()),
                        static_cast<long>(valid_days) * 24 * 60 * 60);
    } else {
        // Expired: set both start and end in the past
        X509_gmtime_adj(X509_get_notBefore(cert.get()),
                        static_cast<long>(valid_days - 1) * 24 * 60 * 60);
        X509_gmtime_adj(X509_get_notAfter(cert.get()),
                        static_cast<long>(valid_days) * 24 * 60 * 60);
    }

    X509_set_pubkey(cert.get(), subject_key);

    // Subject CN
    // Built separately and copied in: OpenSSL 4.0 made X509_get_subject_name return const.
    std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> name(X509_NAME_new(), X509_NAME_free);
    X509_NAME_add_entry_by_txt(name.get(), "CN", MBSTRING_ASC,
        reinterpret_cast<const unsigned char*>(cn), -1, -1, 0);
    X509_set_subject_name(cert.get(), name.get());

    // Issuer
    if (issuer_cert) {
        X509_set_issuer_name(cert.get(), X509_get_subject_name(issuer_cert));
    } else {
        X509_set_issuer_name(cert.get(), name.get()); // self-signed
    }

    // Basic constraints: CA:TRUE for CA certs
    if (!issuer_cert) {
        X509_EXTENSION* ex = X509V3_EXT_conf_nid(nullptr, nullptr,
            NID_basic_constraints, "critical,CA:TRUE");
        if (ex) { X509_add_ext(cert.get(), ex, -1); X509_EXTENSION_free(ex); }
    }

    // Subject Alternative Name
    if (san_dns || san_ip) {
        std::string san_str;
        if (san_dns) san_str += std::string("DNS:") + san_dns;
        if (san_ip)  { if (!san_str.empty()) san_str += ","; san_str += std::string("IP:") + san_ip; }
        X509_EXTENSION* ex = X509V3_EXT_conf_nid(nullptr, nullptr,
            NID_subject_alt_name, san_str.c_str());
        if (ex) { X509_add_ext(cert.get(), ex, -1); X509_EXTENSION_free(ex); }
    }

    if (X509_sign(cert.get(), signing_key, EVP_sha256()) == 0) {
        throw std::runtime_error("X509_sign failed: " + openssl_last_error());
    }
    return cert;
}

// Write X509 to PEM string
std::string cert_to_pem(X509* cert)
{
    BioPtr bio(BIO_new(BIO_s_mem()));
    PEM_write_bio_X509(bio.get(), cert);
    char* data;
    long len = BIO_get_mem_data(bio.get(), &data);
    return std::string(data, static_cast<size_t>(len));
}

std::string key_to_pem(EVP_PKEY* key)
{
    BioPtr bio(BIO_new(BIO_s_mem()));
    PEM_write_bio_PrivateKey(bio.get(), key, nullptr, nullptr, 0, nullptr, nullptr);
    char* data;
    long len = BIO_get_mem_data(bio.get(), &data);
    return std::string(data, static_cast<size_t>(len));
}

// Build client SSL_CTX that trusts the given CA cert PEM
TestSslCtxPtr make_client_ctx(const std::string& ca_pem,
                           bool verify_peer = true)
{
    TestSslCtxPtr ctx(SSL_CTX_new(TLS_client_method()));
    if (!ctx) throw std::runtime_error("SSL_CTX_new (client) failed");

    BioPtr bio(BIO_new_mem_buf(ca_pem.data(), static_cast<int>(ca_pem.size())));
    X509Ptr ca_x509(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr));
    X509_STORE* store = SSL_CTX_get_cert_store(ctx.get());
    X509_STORE_add_cert(store, ca_x509.get());

    SSL_CTX_set_verify(ctx.get(), verify_peer ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, nullptr);
    return ctx;
}

// Build server SSL_CTX with the given cert/key PEM; optionally require client cert
TestSslCtxPtr make_server_ctx(const std::string& cert_pem,
                           const std::string& key_pem,
                           const std::string& ca_pem    = "",
                           bool  require_client_cert    = false)
{
    TestSslCtxPtr ctx(SSL_CTX_new(TLS_server_method()));
    if (!ctx) throw std::runtime_error("SSL_CTX_new (server) failed");

    // Load cert from memory
    BioPtr cbio(BIO_new_mem_buf(cert_pem.data(), static_cast<int>(cert_pem.size())));
    X509Ptr cert(PEM_read_bio_X509(cbio.get(), nullptr, nullptr, nullptr));
    SSL_CTX_use_certificate(ctx.get(), cert.get());

    // Load key from memory
    BioPtr kbio(BIO_new_mem_buf(key_pem.data(), static_cast<int>(key_pem.size())));
    EVP_PKEY* pkey = PEM_read_bio_PrivateKey(kbio.get(), nullptr, nullptr, nullptr);
    SSL_CTX_use_PrivateKey(ctx.get(), pkey);
    EVP_PKEY_free(pkey);

    if (!ca_pem.empty()) {
        BioPtr cabio(BIO_new_mem_buf(ca_pem.data(), static_cast<int>(ca_pem.size())));
        X509Ptr ca_cert(PEM_read_bio_X509(cabio.get(), nullptr, nullptr, nullptr));
        X509_STORE* store = SSL_CTX_get_cert_store(ctx.get());
        X509_STORE_add_cert(store, ca_cert.get());
    }

    if (require_client_cert) {
        SSL_CTX_set_verify(ctx.get(),
            SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
    }
    return ctx;
}

// Perform an in-memory TLS handshake between client_ctx and server_ctx.
// Returns {client_result, server_result} — both should be 1 on success.
// Optionally configure client hostname for SNI/verification before SSL_connect.
std::pair<int, int> do_handshake(SSL_CTX* client_ctx,
                                  SSL_CTX* server_ctx,
                                  const char* client_hostname = nullptr,
                                  bool set_verify_hostname    = false)
{
    // Create BIO pairs: client ↔ server
    BIO* client_bio_internal;
    BIO* client_bio_network;
    BIO_new_bio_pair(&client_bio_internal, 0, &client_bio_network, 0);

    BIO* server_bio_internal;
    BIO* server_bio_network;
    BIO_new_bio_pair(&server_bio_internal, 0, &server_bio_network, 0);

    // Cross-connect: client reads/writes through server_bio_network and vice versa
    TestSslPtr client_ssl(SSL_new(client_ctx));
    TestSslPtr server_ssl(SSL_new(server_ctx));

    SSL_set_bio(client_ssl.get(), server_bio_network, client_bio_internal);
    SSL_set_bio(server_ssl.get(), client_bio_network, server_bio_internal);

    if (client_hostname) {
        SSL_set_tlsext_host_name(client_ssl.get(), client_hostname); // SNI
        if (set_verify_hostname) {
            // As in udaClientSSL.cpp: an IP literal is matched against IP SANs, a name
            // against DNS SANs. (SSL_set1_host, which used to guess, is deprecated in
            // OpenSSL 4.0, and set1_host there no longer accepts an IP literal.)
            X509_VERIFY_PARAM* param = SSL_get0_param(client_ssl.get());
            unsigned char ip_buf[16];
            const bool is_ip = inet_pton(AF_INET, client_hostname, ip_buf) == 1
                            || inet_pton(AF_INET6, client_hostname, ip_buf) == 1;
            if (is_ip) {
                X509_VERIFY_PARAM_set1_ip_asc(param, client_hostname);
            } else {
                X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
                X509_VERIFY_PARAM_set1_host(param, client_hostname, 0);
            }
        }
    }

    // Drive the handshake by alternating SSL_connect / SSL_accept calls
    // until both complete or one fails fatally.
    int client_result = -1;
    int server_result = -1;
    for (int i = 0; i < 100; ++i) {
        if (client_result <= 0) client_result = SSL_connect(client_ssl.get());
        if (server_result <= 0) server_result = SSL_accept(server_ssl.get());
        if (client_result == 1 && server_result == 1) break;

        const int c_err = SSL_get_error(client_ssl.get(), client_result);
        const int s_err = SSL_get_error(server_ssl.get(), server_result);
        if (c_err != SSL_ERROR_WANT_READ && c_err != SSL_ERROR_WANT_WRITE &&
            s_err != SSL_ERROR_WANT_READ && s_err != SSL_ERROR_WANT_WRITE) {
            break;
        }
    }

    return {client_result, server_result};
}

} // namespace

// -------------------------------------------------------------------------
// Test fixtures — generate CA and server cert once per binary

namespace {

struct TlsFixture {
    TestEvpPkeyPtr ca_key;
    X509Ptr    ca_cert;
    std::string ca_pem;

    TestEvpPkeyPtr server_key;
    X509Ptr    server_cert;
    std::string server_cert_pem;
    std::string server_key_pem;

    TestEvpPkeyPtr client_key;
    X509Ptr    client_cert;
    std::string client_cert_pem;
    std::string client_key_pem;

    TlsFixture()
    {
        SSL_library_init();
        SSL_load_error_strings();

        ca_key  = generate_key();
        ca_cert = make_cert(ca_key.get(), ca_key.get(), nullptr, "Test CA");
        ca_pem  = cert_to_pem(ca_cert.get());

        server_key      = generate_key();
        server_cert     = make_cert(server_key.get(), ca_key.get(), ca_cert.get(),
                                    "test-server.example.com",
                                    365,
                                    "test-server.example.com"); // DNS SAN
        server_cert_pem = cert_to_pem(server_cert.get());
        server_key_pem  = key_to_pem(server_key.get());

        client_key      = generate_key();
        client_cert     = make_cert(client_key.get(), ca_key.get(), ca_cert.get(), "Test Client");
        client_cert_pem = cert_to_pem(client_cert.get());
        client_key_pem  = key_to_pem(client_key.get());
    }
};

const TlsFixture& fixture()
{
    static const TlsFixture f;
    return f;
}

} // namespace

// -------------------------------------------------------------------------
// Tests

TEST_CASE("TLS server-only: valid cert, matching hostname — handshake succeeds", "[tls_integration]")
{
    const auto& f  = fixture();
    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    TestSslCtxPtr s_ctx = make_server_ctx(f.server_cert_pem, f.server_key_pem);

    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "test-server.example.com", true);
    REQUIRE( c_res == 1 );
    REQUIRE( s_res == 1 );
}

TEST_CASE("TLS server-only: hostname mismatch — client rejects handshake", "[tls_integration]")
{
    const auto& f  = fixture();
    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    TestSslCtxPtr s_ctx = make_server_ctx(f.server_cert_pem, f.server_key_pem);

    // Connect to "wrong-host.example.com" but cert only has SAN for test-server.example.com
    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "wrong-host.example.com", true);
    REQUIRE( c_res != 1 ); // client must reject
}

TEST_CASE("TLS server-only: no hostname set — cert trust still checked", "[tls_integration]")
{
    const auto& f  = fixture();
    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    TestSslCtxPtr s_ctx = make_server_ctx(f.server_cert_pem, f.server_key_pem);

    // No hostname set at all (no SNI, no hostname check) — should succeed because the
    // CA is trusted and OpenSSL does not enforce hostname matching unless SSL_set1_host is called.
    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              nullptr, false);
    REQUIRE( c_res == 1 );
    REQUIRE( s_res == 1 );
}

TEST_CASE("TLS server-only: untrusted CA — client rejects handshake", "[tls_integration]")
{
    const auto& f = fixture();

    // Client trusts a different CA (freshly generated for this test)
    auto other_ca_key  = generate_key();
    auto other_ca_cert = make_cert(other_ca_key.get(), other_ca_key.get(), nullptr, "Other CA");
    const std::string other_ca_pem = cert_to_pem(other_ca_cert.get());

    TestSslCtxPtr c_ctx = make_client_ctx(other_ca_pem, true); // trusts OTHER CA
    TestSslCtxPtr s_ctx = make_server_ctx(f.server_cert_pem, f.server_key_pem);

    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "test-server.example.com", true);
    REQUIRE( c_res != 1 ); // client must reject (cert signed by test CA, not other CA)
}

TEST_CASE("TLS server-only: expired server cert — client rejects handshake", "[tls_integration]")
{
    const auto& f = fixture();

    // Generate a cert that expired a day ago
    auto exp_key  = generate_key();
    auto exp_cert = make_cert(exp_key.get(), f.ca_key.get(), f.ca_cert.get(),
                               "test-server.example.com",
                               -1, // expired yesterday
                               "test-server.example.com");
    const std::string exp_cert_pem = cert_to_pem(exp_cert.get());
    const std::string exp_key_pem  = key_to_pem(exp_key.get());

    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    TestSslCtxPtr s_ctx = make_server_ctx(exp_cert_pem, exp_key_pem);

    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "test-server.example.com", true);
    REQUIRE( c_res != 1 ); // client must reject expired cert
}

TEST_CASE("TLS server-only: IP SAN — client matches IP address", "[tls_integration]")
{
    const auto& f = fixture();

    auto ip_key  = generate_key();
    auto ip_cert = make_cert(ip_key.get(), f.ca_key.get(), f.ca_cert.get(),
                              "127.0.0.1",
                              365,
                              nullptr,  // no DNS SAN
                              "127.0.0.1"); // IP SAN
    const std::string ip_cert_pem = cert_to_pem(ip_cert.get());
    const std::string ip_key_pem  = key_to_pem(ip_key.get());

    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    TestSslCtxPtr s_ctx = make_server_ctx(ip_cert_pem, ip_key_pem);

    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "127.0.0.1", true);
    REQUIRE( c_res == 1 );
    REQUIRE( s_res == 1 );
}

TEST_CASE("Mutual TLS: both certs valid — handshake succeeds", "[tls_integration]")
{
    const auto& f = fixture();

    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);

    // Load client cert/key into client_ctx
    BioPtr ccbio(BIO_new_mem_buf(f.client_cert_pem.data(), static_cast<int>(f.client_cert_pem.size())));
    X509Ptr cc(PEM_read_bio_X509(ccbio.get(), nullptr, nullptr, nullptr));
    SSL_CTX_use_certificate(c_ctx.get(), cc.get());
    BioPtr ckbio(BIO_new_mem_buf(f.client_key_pem.data(), static_cast<int>(f.client_key_pem.size())));
    EVP_PKEY* ck = PEM_read_bio_PrivateKey(ckbio.get(), nullptr, nullptr, nullptr);
    SSL_CTX_use_PrivateKey(c_ctx.get(), ck);
    EVP_PKEY_free(ck);

    // Server requires client cert; trusts our test CA
    TestSslCtxPtr s_ctx = make_server_ctx(f.server_cert_pem, f.server_key_pem, f.ca_pem, true);

    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "test-server.example.com", true);
    REQUIRE( c_res == 1 );
    REQUIRE( s_res == 1 );
}

TEST_CASE("Mutual TLS: no client cert — server rejects", "[tls_integration]")
{
    const auto& f = fixture();

    // Client has no client cert loaded
    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    // Server requires client cert
    TestSslCtxPtr s_ctx = make_server_ctx(f.server_cert_pem, f.server_key_pem, f.ca_pem, true);

    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "test-server.example.com", true);
    REQUIRE( s_res != 1 ); // server must reject (no client cert)
}

TEST_CASE("Mutual TLS: invalid (self-signed) client cert — server rejects", "[tls_integration]")
{
    const auto& f = fixture();

    // Client uses a self-signed cert (not signed by the CA the server trusts)
    auto rogue_key  = generate_key();
    auto rogue_cert = make_cert(rogue_key.get(), rogue_key.get(), nullptr, "Rogue Client");
    const std::string rogue_cert_pem = cert_to_pem(rogue_cert.get());
    const std::string rogue_key_pem  = key_to_pem(rogue_key.get());

    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    BioPtr rcbio(BIO_new_mem_buf(rogue_cert_pem.data(), static_cast<int>(rogue_cert_pem.size())));
    X509Ptr rc(PEM_read_bio_X509(rcbio.get(), nullptr, nullptr, nullptr));
    SSL_CTX_use_certificate(c_ctx.get(), rc.get());
    BioPtr rkbio(BIO_new_mem_buf(rogue_key_pem.data(), static_cast<int>(rogue_key_pem.size())));
    EVP_PKEY* rk = PEM_read_bio_PrivateKey(rkbio.get(), nullptr, nullptr, nullptr);
    SSL_CTX_use_PrivateKey(c_ctx.get(), rk);
    EVP_PKEY_free(rk);

    TestSslCtxPtr s_ctx = make_server_ctx(f.server_cert_pem, f.server_key_pem, f.ca_pem, true);

    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "test-server.example.com", false);
    REQUIRE( s_res != 1 ); // server must reject rogue cert
}

TEST_CASE("Mutual TLS: expired client cert — server rejects", "[tls_integration]")
{
    const auto& f = fixture();
    // Generate a client cert that expired yesterday
    auto exp_client_key  = generate_key();
    auto exp_client_cert = make_cert(exp_client_key.get(), f.ca_key.get(), f.ca_cert.get(),
                                     "Expired Client", -1); // expired
    const std::string exp_cert_pem = cert_to_pem(exp_client_cert.get());
    const std::string exp_key_pem  = key_to_pem(exp_client_key.get());

    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    BioPtr ccbio(BIO_new_mem_buf(exp_cert_pem.data(), static_cast<int>(exp_cert_pem.size())));
    X509Ptr cc(PEM_read_bio_X509(ccbio.get(), nullptr, nullptr, nullptr));
    SSL_CTX_use_certificate(c_ctx.get(), cc.get());
    BioPtr ckbio(BIO_new_mem_buf(exp_key_pem.data(), static_cast<int>(exp_key_pem.size())));
    EVP_PKEY* ck = PEM_read_bio_PrivateKey(ckbio.get(), nullptr, nullptr, nullptr);
    SSL_CTX_use_PrivateKey(c_ctx.get(), ck);
    EVP_PKEY_free(ck);

    TestSslCtxPtr s_ctx = make_server_ctx(f.server_cert_pem, f.server_key_pem, f.ca_pem, true);
    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "test-server.example.com", true);
    REQUIRE( s_res != 1 ); // server must reject expired client cert
}

TEST_CASE("TLS server-only: IP SAN mismatch — client rejects wrong IP", "[tls_integration]")
{
    const auto& f = fixture();
    auto ip_key  = generate_key();
    auto ip_cert = make_cert(ip_key.get(), f.ca_key.get(), f.ca_cert.get(),
                              "127.0.0.1", 365, nullptr, "127.0.0.1");
    const std::string ip_cert_pem = cert_to_pem(ip_cert.get());
    const std::string ip_key_pem  = key_to_pem(ip_key.get());

    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    TestSslCtxPtr s_ctx = make_server_ctx(ip_cert_pem, ip_key_pem);

    // Cert has SAN for 127.0.0.1, but client verifies against 192.0.2.1
    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(), "192.0.2.1", true);
    REQUIRE( c_res != 1 ); // client must reject: cert IP SAN does not match
}

TEST_CASE("TLS server-only: wildcard DNS SAN matches subdomain", "[tls_integration]")
{
    const auto& f = fixture();
    auto wc_key  = generate_key();
    auto wc_cert = make_cert(wc_key.get(), f.ca_key.get(), f.ca_cert.get(),
                              "*.example.com", 365, "*.example.com");
    const std::string wc_cert_pem = cert_to_pem(wc_cert.get());
    const std::string wc_key_pem  = key_to_pem(wc_key.get());

    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    TestSslCtxPtr s_ctx = make_server_ctx(wc_cert_pem, wc_key_pem);

    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(), "host.example.com", true);
    REQUIRE( c_res == 1 );
    REQUIRE( s_res == 1 );
}

TEST_CASE("TLS server-only: partial wildcard rejected with NO_PARTIAL_WILDCARDS flag", "[tls_integration]")
{
    const auto& f = fixture();
    auto wc_key  = generate_key();
    auto wc_cert = make_cert(wc_key.get(), f.ca_key.get(), f.ca_cert.get(),
                              "*.example.com", 365, "*.example.com");
    const std::string wc_cert_pem = cert_to_pem(wc_cert.get());
    const std::string wc_key_pem  = key_to_pem(wc_key.get());

    TestSslCtxPtr c_ctx = make_client_ctx(f.ca_pem, true);
    TestSslCtxPtr s_ctx = make_server_ctx(wc_cert_pem, wc_key_pem);

    // X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS means *.example.com does NOT match
    // deep.sub.example.com (only single-label wildcards are allowed)
    const auto [c_res, s_res] = do_handshake(c_ctx.get(), s_ctx.get(),
                                              "deep.sub.example.com", true);
    REQUIRE( c_res != 1 ); // wildcard *.example.com should not match deep.sub.example.com
}

#ifndef _WIN32
namespace {

// Sets or unsets an environment variable for one scope and restores it afterwards.
struct EnvGuard {
    std::string name;
    std::string old;
    bool had;
    EnvGuard(const char* n, const char* value) : name(n)
    {
        const char* o = std::getenv(n);
        had = o != nullptr;
        if (had) old = o;
        if (value) setenv(n, value, 1); else unsetenv(n);
    }
    ~EnvGuard()
    {
        if (had) setenv(name.c_str(), old.c_str(), 1); else unsetenv(name.c_str());
    }
};

struct TempFile {
    std::string path;
    explicit TempFile(const std::string& content)
    {
        char tmpl[] = "/tmp/uda_tls_ca_XXXXXX";
        int fd = mkstemp(tmpl);
        path = tmpl;
        const ssize_t n = write(fd, content.data(), content.size());
        (void)n;
        close(fd);
    }
    ~TempFile() { unlink(path.c_str()); }
};

// Runs startUdaClientSSL() against one end of a socketpair (hostname unknown unless given).
// Returns the status code and the number of bytes the client wrote to the other end.
std::pair<int, ssize_t> run_client(const char* token, const char* hostname = "",
                                          const char* verify_hostname = nullptr)
{
    const auto& f = fixture();
    TempFile ca(f.ca_pem);
    EnvGuard e_token("UDA_AUTH_TOKEN", token);
    EnvGuard e_mode("UDA_CLIENT_TLS_MODE", "server");
    EnvGuard e_ca("UDA_CLIENT_TLS_CA_CERT", ca.path.c_str());
    EnvGuard e_verify("UDA_CLIENT_TLS_VERIFY_HOSTNAME", verify_hostname);
    EnvGuard e_legacy_auth("UDA_CLIENT_SSL_AUTHENTICATE", nullptr);
    EnvGuard e_legacy_ca2("UDA_CLIENT_CA_SSL_CERT", nullptr);

    struct FdPair {
        int fd[2] = {-1, -1};
        ~FdPair() { for (int f : fd) if (f >= 0) close(f); }
    } sv;
    // Resets the client's global SSL state however the scope is left.
    struct SslStateReset {
        ~SslStateReset() { closeUdaClientSSL(); putUdaClientSSLSocket(-1); putClientHostname(""); }
    } reset;

    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, sv.fd) == 0);
    // Non-blocking so a handshake that starts returns WANT_READ instead of waiting for a server.
    fcntl(sv.fd[0], F_SETFL, fcntl(sv.fd[0], F_GETFL) | O_NONBLOCK);

    putClientHost(nullptr);
    putClientHostname(hostname);
    putUdaClientSSLSocket(sv.fd[0]);

    REQUIRE(initUdaClientSSL() == 0);
    const int rc = startUdaClientSSL();

    pollfd pfd{sv.fd[1], POLLIN, 0};
    ssize_t received = 0;
    if (poll(&pfd, 1, 200) > 0) {
        char buf[4096];
        received = recv(sv.fd[1], buf, sizeof(buf), MSG_DONTWAIT);
    }

    return {rc, received};
}

} // namespace

TEST_CASE("Client with a token refuses TLS to a server whose hostname is unknown", "[tls][token]")
{
    const auto [rc, received] = run_client("header.payload.signature");
    REQUIRE(rc == UDA_TLS_ERR_HOSTNAME_MISMATCH);
    REQUIRE(received == 0); // no ClientHello left the client
}

TEST_CASE("Client without a token still starts the TLS handshake when hostname is unknown", "[tls][token]")
{
    const auto [rc, received] = run_client(nullptr);
    REQUIRE(rc != UDA_TLS_ERR_HOSTNAME_MISMATCH);
    REQUIRE(received > 0); // ClientHello was sent
}

TEST_CASE("Client with a token refuses TLS when hostname verification is disabled", "[tls][token]")
{
    const auto [rc, received] = run_client("header.payload.signature", "uda.example.org", "0");
    REQUIRE(rc == UDA_TLS_ERR_HOSTNAME_MISMATCH);
    REQUIRE(received == 0);
}

TEST_CASE("An empty token counts as no token: TLS starts when hostname verification is disabled", "[tls][token]")
{
    const auto [rc, received] = run_client("", "uda.example.org", "0");
    REQUIRE(rc != UDA_TLS_ERR_HOSTNAME_MISMATCH);
    REQUIRE(received > 0);
}

TEST_CASE("Client without a token still starts TLS when hostname verification is disabled", "[tls][token]")
{
    const auto [rc, received] = run_client(nullptr, "uda.example.org", "0");
    REQUIRE(rc != UDA_TLS_ERR_HOSTNAME_MISMATCH);
    REQUIRE(received > 0);
}

// The 2.9.3 spelling of the client CA variable still works; the swapped spelling that never shipped does not.
namespace {
int init_client_with_only(const char* ca_variable, const std::string& ca_path)
{
    EnvGuard e_mode("UDA_CLIENT_TLS_MODE", "server");
    EnvGuard e_canonical("UDA_CLIENT_TLS_CA_CERT", nullptr);
    EnvGuard e_shipped("UDA_CLIENT_CA_SSL_CERT", nullptr);
    EnvGuard e_swapped("UDA_CLIENT_CA_TLS_CERT", nullptr);
    EnvGuard e_only(ca_variable, ca_path.c_str());
    struct SslStateReset {
        ~SslStateReset() { closeUdaClientSSL(); putUdaClientSSLSocket(-1); putClientHostname(""); }
    } reset;
    putClientHost(nullptr);
    putClientHostname("uda.example.org");
    return initUdaClientSSL();
}
} // namespace

TEST_CASE("The shipped UDA_CLIENT_CA_SSL_CERT spelling loads a CA, the swapped one does not", "[tls][env]")
{
    const auto& f = fixture();
    TempFile ca(f.ca_pem);
    CHECK(init_client_with_only("UDA_CLIENT_CA_SSL_CERT", ca.path) == 0);
    CHECK(init_client_with_only("UDA_CLIENT_CA_TLS_CERT", ca.path) != 0);
    CHECK(init_client_with_only("UDA_CLIENT_TLS_CA_CERT", ca.path) == 0);
}

// -------------------------------------------------------------------------
// Socket I/O of the server's TLS reader (uda-8xg.15). A raw OpenSSL client handshakes with startUdaServerSSL() over a
// socketpair and sends one small message; the server reads it back through readUdaServerSSL() in pieces. After the
// first piece the rest of the plaintext sits inside OpenSSL while the socket is empty, so a reader that waits on the
// socket alone does not return until its idle limit expires.

namespace {

struct ServerTlsSession {
    int fd[2] = {-1, -1};
    std::string cert_path, key_path;
    std::thread client;
    std::atomic<bool> done{false};
    int send_bytes;

    explicit ServerTlsSession(int bytes) : send_bytes(bytes) {}

    ~ServerTlsSession()
    {
        done = true;
        if (client.joinable()) client.join();
        closeUdaServerSSL();
        for (int f : fd) if (f >= 0) close(f);
        if (!cert_path.empty()) unlink(cert_path.c_str());
        if (!key_path.empty()) unlink(key_path.c_str());
    }
};

std::string write_temp(const std::string& content)
{
    char tmpl[] = "/tmp/uda_tls_srv_XXXXXX";
    int fd = mkstemp(tmpl);
    const ssize_t n = write(fd, content.data(), content.size());
    (void)n;
    close(fd);
    return tmpl;
}

} // namespace

TEST_CASE("readUdaServerSSL returns buffered plaintext without waiting for the socket", "[tls][socket_io]")
{
    const auto& f = fixture();
    ServerTlsSession session(4000);
    session.cert_path = write_temp(f.server_cert_pem);
    session.key_path = write_temp(f.server_key_pem);

    EnvGuard e_mode("UDA_SERVER_TLS_MODE", "server");
    EnvGuard e_cert("UDA_SERVER_TLS_CERT", session.cert_path.c_str());
    EnvGuard e_key("UDA_SERVER_TLS_KEY", session.key_path.c_str());

    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, session.fd) == 0);

    session.client = std::thread([&session, &f] {
        TestSslCtxPtr ctx = make_client_ctx(f.ca_pem, true);
        TestSslPtr ssl(SSL_new(ctx.get()));
        SSL_set_fd(ssl.get(), session.fd[1]);
        SSL_set1_host(ssl.get(), "test-server.example.com");
        if (SSL_connect(ssl.get()) != 1) return;
        std::vector<char> msg(session.send_bytes);
        for (size_t i = 0; i < msg.size(); ++i) msg[i] = static_cast<char>('A' + i % 23);
        SSL_write(ssl.get(), msg.data(), static_cast<int>(msg.size()));
        while (!session.done) usleep(10000);
    });

    putUdaServerSSLSocket(session.fd[0]);
    REQUIRE(startUdaServerSSL() == 0);

    int tot_block_time = 0;
    int timeout = 3;
    IoData io{&tot_block_time, &timeout};

    std::vector<char> got;
    const auto t0 = std::chrono::steady_clock::now();
    while (got.size() < static_cast<size_t>(session.send_bytes)) {
        char piece[100];
        const int n = readUdaServerSSL(&io, piece, sizeof piece);
        REQUIRE(n > 0);
        got.insert(got.end(), piece, piece + n);
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    REQUIRE(got.size() == 4000);
    for (size_t i = 0; i < got.size(); ++i) REQUIRE(got[i] == static_cast<char>('A' + i % 23));
    REQUIRE(elapsed < 1000);    // every piece after the first is already decrypted
}

namespace {

std::set<std::string> environment_now()
{
    std::set<std::string> variables;
    for (char** variable = environ; *variable != nullptr; ++variable) variables.insert(*variable);
    return variables;
}

// The names only: a failure is printed in the test log, and the values can be secrets
std::set<std::string> changed_variables(const std::set<std::string>& before)
{
    const auto now = environment_now();
    std::vector<std::string> changed;
    std::set_symmetric_difference(before.begin(), before.end(), now.begin(), now.end(), std::back_inserter(changed));
    std::set<std::string> names;
    for (const auto& variable : changed) names.insert(variable.substr(0, variable.find('=')));
    return names;
}

} // namespace

// Neither side may write the environment: setenv() races with getenv() in other threads of the application, and child
// processes inherit what it sets. UDA_SSL_INITIALISED was written before 2.10.1; one that is still set has no effect.
TEST_CASE("TLS opens, closes and opens again without changing the environment", "[tls][env]")
{
    const auto& f = fixture();
    TempFile ca(f.ca_pem), cert(f.server_cert_pem), key(f.server_key_pem);
    EnvGuard e_client_mode("UDA_CLIENT_TLS_MODE", "server");
    EnvGuard e_ca("UDA_CLIENT_TLS_CA_CERT", ca.path.c_str());
    EnvGuard e_verify("UDA_CLIENT_TLS_VERIFY_HOSTNAME", nullptr);
    EnvGuard e_token("UDA_AUTH_TOKEN", nullptr);
    EnvGuard e_mode("UDA_SERVER_TLS_MODE", "server");
    EnvGuard e_cert("UDA_SERVER_TLS_CERT", cert.path.c_str());
    EnvGuard e_key("UDA_SERVER_TLS_KEY", key.path.c_str());

    for (const char* preset : {static_cast<const char*>(nullptr), "1"}) {
        EnvGuard e_init("UDA_SSL_INITIALISED", preset);
        const auto before = environment_now();

        for (int session = 0; session < 2; ++session) {
            INFO("UDA_SSL_INITIALISED " << (preset ? preset : "unset") << ", session " << session);
            int fd[2];
            REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, fd) == 0);

            // The two sides keep separate state, so one process can be both
            putUdaServerSSLSocket(fd[0]);
            int server_rc = -1;
            std::thread server([&server_rc] { server_rc = startUdaServerSSL(); });
            putClientHost(nullptr);
            putClientHostname("test-server.example.com");
            putUdaClientSSLSocket(fd[1]);
            const int init_rc = initUdaClientSSL();
            const int client_rc = init_rc == 0 ? startUdaClientSSL() : init_rc;
            if (client_rc != 0) shutdown(fd[1], SHUT_RDWR);     // so that the server does not wait for its deadline
            server.join();
            CHECK(client_rc == 0);
            CHECK(server_rc == 0);
            CHECK_FALSE(getUdaClientSSLDisabled());
            CHECK_FALSE(getUdaServerSSLDisabled());
            CHECK(changed_variables(before) == std::set<std::string>{});

            closeUdaClientSSL();
            closeUdaServerSSL();
            CHECK(getUdaClientSSLDisabled());
            CHECK(getUdaServerSSLDisabled());
            CHECK(changed_variables(before) == std::set<std::string>{});
            close(fd[0]);
            close(fd[1]);
        }
    }
    putClientHostname("");
}

// After the handshake too, a client that stops part of the way through a record is not waited for beyond the idle limit.
// The socket itself stays blocking, for the writes.
TEST_CASE("readUdaServerSSL applies the idle limit to the rest of a record", "[tls][socket_io]")
{
    const auto& f = fixture();
    ServerTlsSession session(0);
    session.cert_path = write_temp(f.server_cert_pem);
    session.key_path = write_temp(f.server_key_pem);

    EnvGuard e_mode("UDA_SERVER_TLS_MODE", "server");
    EnvGuard e_cert("UDA_SERVER_TLS_CERT", session.cert_path.c_str());
    EnvGuard e_key("UDA_SERVER_TLS_KEY", session.key_path.c_str());

    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, session.fd) == 0);

    std::atomic<int> next{0};       // the step the client may take
    session.client = std::thread([&] {
        const auto wait_for_step = [&](int step) {
            while (next < step && !session.done) usleep(1000);
        };
        TestSslCtxPtr ctx = make_client_ctx(f.ca_pem, true);
        TestSslPtr ssl(SSL_new(ctx.get()));
        SSL_set_fd(ssl.get(), session.fd[1]);
        SSL_set1_host(ssl.get(), "test-server.example.com");
        if (SSL_connect(ssl.get()) != 1) return;
        BIO* records = BIO_new(BIO_s_mem());
        BIO_up_ref(records);
        SSL_set0_wbio(ssl.get(), records);
        const auto encrypt = [&](const char* text) {
            SSL_write(ssl.get(), text, 4);
            char* data = nullptr;
            const long size = BIO_get_mem_data(records, &data);
            std::string bytes(data, size);
            (void)BIO_reset(records);
            return bytes;
        };
        const auto send = [&](const std::string& bytes) {
            const ssize_t ignored = write(session.fd[1], bytes.data(), bytes.size());
            (void)ignored;
        };

        wait_for_step(1);       // a whole record and half of another, the rest of it a little later
        const std::string first = encrypt("one."), second = encrypt("two.");
        send(first + second.substr(0, second.size() / 2));
        usleep(500000);
        send(second.substr(second.size() / 2));

        wait_for_step(2);       // the server must send something before it can return the data
        SSL_key_update(ssl.get(), SSL_KEY_UPDATE_REQUESTED);
        send(encrypt("key."));

        wait_for_step(3);       // half a record, and nothing more
        const std::string last = encrypt("end.");
        send(last.substr(0, last.size() / 2));
        while (!session.done) usleep(10000);
        BIO_free(records);
    });

    putUdaServerSSLSocket(session.fd[0]);
    REQUIRE(startUdaServerSSL() == 0);

    int tot_block_time = 0;
    int timeout = 1;
    IoData io{&tot_block_time, &timeout};
    const auto read_text = [&](long long& elapsed) {
        char piece[100];
        const long long start = udaMonotonicMs();
        const int n = readUdaServerSSL(&io, piece, sizeof piece);
        elapsed = udaMonotonicMs() - start;
        CHECK((fcntl(session.fd[0], F_GETFL) & O_NONBLOCK) == 0);
        return n > 0 ? std::string(piece, n) : std::string("failed");
    };
    long long elapsed = 0;

    next = 1;
    CHECK(read_text(elapsed) == "one.");
    CHECK(elapsed < 400);
    CHECK(read_text(elapsed) == "two.");
    next = 2;
    CHECK(read_text(elapsed) == "key.");
    char reply[] = "pong";
    CHECK(writeUdaServerSSL(&io, reply, 4) == 4);
    CHECK((fcntl(session.fd[0], F_GETFL) & O_NONBLOCK) == 0);
    next = 3;

    // Without the limit the read does not return: end it after a while, and fail
    std::atomic<bool> returned{false};
    std::atomic<bool> blocking_while_waiting{false};    // as programs started by plugins need it: they share the flags
    std::thread rescue([&] {
        usleep(500000);
        blocking_while_waiting = (fcntl(session.fd[0], F_GETFL) & O_NONBLOCK) == 0;
        for (int i = 0; i < 350 && !returned; ++i) usleep(10000);
        if (!returned) shutdown(session.fd[0], SHUT_RD);
    });
    CHECK(read_text(elapsed) == "failed");
    returned = true;
    rescue.join();
    CHECK(elapsed >= 950);
    CHECK(elapsed < 1500);
    CHECK(tot_block_time > 1000);
    CHECK(blocking_while_waiting);
}

// During the handshake the socket is non-blocking, and SSL_get_error() reports "try again" as a failure if any earlier
// error is still in OpenSSL's queue. Code that shares the process (a plugin) may leave one there.
TEST_CASE("An error left in OpenSSL's queue does not fail the server's reads and writes", "[tls][socket_io][handshake]")
{
    const auto& f = fixture();
    constexpr int REPLY = 4 * 1024 * 1024;      // more than the socket holds: the write has to wait
    ServerTlsSession session(0);
    session.cert_path = write_temp(f.server_cert_pem);
    session.key_path = write_temp(f.server_key_pem);

    EnvGuard e_mode("UDA_SERVER_TLS_MODE", "server");
    EnvGuard e_cert("UDA_SERVER_TLS_CERT", session.cert_path.c_str());
    EnvGuard e_key("UDA_SERVER_TLS_KEY", session.key_path.c_str());

    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, session.fd) == 0);

    std::atomic<int> received{0};
    session.client = std::thread([&] {
        TestSslCtxPtr ctx = make_client_ctx(f.ca_pem, true);
        TestSslPtr ssl(SSL_new(ctx.get()));
        SSL_set_fd(ssl.get(), session.fd[1]);
        SSL_set1_host(ssl.get(), "test-server.example.com");
        if (SSL_connect(ssl.get()) != 1) return;
        // One record in two halves: after the first the server has bytes to read but nothing to decrypt
        BIO* record = BIO_new(BIO_s_mem());
        BIO_up_ref(record);
        SSL_set0_wbio(ssl.get(), record);
        SSL_write(ssl.get(), "ping", 4);
        char* data = nullptr;
        const long size = BIO_get_mem_data(record, &data);
        bool sent = write(session.fd[1], data, size / 2) == size / 2;
        usleep(200000);
        sent = sent && write(session.fd[1], data + size / 2, size - size / 2) == size - size / 2;
        BIO_free(record);
        usleep(200000);
        std::vector<char> piece(65536);
        while (sent && received < REPLY) {
            const int n = SSL_read(ssl.get(), piece.data(), static_cast<int>(piece.size()));
            if (n <= 0) break;
            received += n;
        }
    });

    const auto leave_an_error = [] {
        BioPtr empty(BIO_new_mem_buf("", 0));
        X509Ptr none(PEM_read_bio_X509(empty.get(), nullptr, nullptr, nullptr));
        REQUIRE(ERR_peek_error() != 0);
    };
    struct Deadline {
        ServerTlsSession& session;
        explicit Deadline(ServerTlsSession& s) : session(s)
        {
            uda::server::startHandshakeDeadline(session.fd[0], udaMonotonicMs(), 20);
        }
        ~Deadline()
        {
            uda::server::endHandshakeDeadline();
            if (session.client.joinable()) {    // the test failed, and the client is still waiting for its reply
                signal(SIGPIPE, SIG_IGN);
                shutdown(session.fd[0], SHUT_RDWR);
            }
        }
    } deadline(session);

    putUdaServerSSLSocket(session.fd[0]);
    REQUIRE(startUdaServerSSL() == 0);

    int tot_block_time = 0;
    int timeout = 3;
    IoData io{&tot_block_time, &timeout};
    char piece[100];
    leave_an_error();
    REQUIRE(readUdaServerSSL(&io, piece, sizeof piece) == 4);

    const std::vector<char> reply(REPLY, 'x');
    leave_an_error();
    REQUIRE(writeUdaServerSSL(&io, reply.data(), REPLY) == REPLY);
    session.client.join();
    REQUIRE(received == REPLY);
}

#endif // _WIN32
