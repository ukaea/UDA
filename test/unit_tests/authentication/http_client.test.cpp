// Tests for the shared HTTP client (source/authentication/http_client.cpp): the parts that
// do not need a server. A file:// URL drives a real curl transfer through the same write
// path an HTTPS response takes.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <string>
#include <unistd.h>

#include <authentication/auth_error.h>
#include <authentication/http_client.h>

using namespace uda::authentication;

namespace {

struct TempFile {
    std::string path;
    explicit TempFile(std::size_t bytes)
    {
        char name[] = "/tmp/uda-http-client-XXXXXX";
        const int fd = mkstemp(name);
        REQUIRE(fd >= 0);
        close(fd);
        path = name;
        std::ofstream out(path, std::ios::binary);
        const std::string chunk(64 * 1024, 'x');
        for (std::size_t written = 0; written < bytes; written += chunk.size()) {
            out.write(chunk.data(), static_cast<std::streamsize>(std::min(chunk.size(), bytes - written)));
        }
    }
    ~TempFile() { std::remove(path.c_str()); }
    std::string url() const { return "file://" + path; }
};

HttpOptions local_options()
{
    HttpOptions opts;
    opts.require_https = false; // file:// is a test stand-in for a response body
    return opts;
}

} // namespace

TEST_CASE("a response is returned in full", "[http_client]")
{
    const TempFile file(100 * 1024);
    const std::string body = http_get(file.url(), local_options());
    CHECK(body.size() == 100 * 1024);
}

TEST_CASE("a response larger than the cap is refused, not buffered", "[http_client]")
{
    const TempFile file(5 * 1024 * 1024);
    try {
        (void)http_get(file.url(), local_options());
        FAIL("expected the oversized response to be refused");
    } catch (const AuthError& e) {
        CHECK(e.code == AuthErrorCode::JwksFetchFailed);
        CHECK(std::string(e.what()).find("refusing to buffer") != std::string::npos);
    }
}

TEST_CASE("a server that cannot be reached is reported as unreachable", "[http_client]")
{
    // Port 1 on loopback: nothing listens there, so the connection is refused at once.
    try {
        (void)http_get("http://127.0.0.1:1/jwks.json", local_options());
        FAIL("expected the connection to be refused");
    } catch (const AuthError& e) {
        CHECK(e.code == AuthErrorCode::IdpUnreachable);
    }
}

TEST_CASE("a missing resource is a fetch failure, not an unreachable server", "[http_client]")
{
    try {
        (void)http_get("file:///nonexistent/uda/jwks.json", local_options());
        FAIL("expected the missing file to be refused");
    } catch (const AuthError& e) {
        CHECK(e.code == AuthErrorCode::JwksFetchFailed);
    }
}

TEST_CASE("a failed transfer throws and releases its handle", "[http_client]")
{
    // Repeated failures exercise the cleanup path; a leak here shows up under ASan/leaks.
    for (int i = 0; i < 50; ++i) {
        CHECK_THROWS_AS(http_get("file:///nonexistent/uda/jwks.json", local_options()), AuthError);
    }
}
