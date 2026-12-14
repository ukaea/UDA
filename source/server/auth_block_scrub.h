#pragma once

// What the server keeps of the client's bearer token.
//
// The client block that plugins read never holds the token. The server decodes it only at the handshake and only when
// authentication is configured, and overwrites it when the gate has answered. In every other case the payload is read
// into a scratch buffer, zeroed and dropped (udaDiscardAuthenticationPayload). This is about what the server hands on:
// it does not promise that no copy exists anywhere in the process, since the token verifier (jwt-cpp) and the C library
// keep their own copies while a token is being checked, and those are not zeroed.

#include <cstdlib>
#include <string>

#include <clientserver/udaDefines.h>
#include <clientserver/udaStructs.h>
#include <clientserver/xdrlib.h>

namespace uda::server {

// True when this server verifies bearer tokens: built with OIDC support and UDA_SERVER_AUTHENTICATION set and not
// empty. Otherwise there is nothing to verify a token against and it is never decoded.
inline bool serverAuthConfigured()
{
#ifdef OIDCAUTHENTICATION
    const char* env = std::getenv("UDA_SERVER_AUTHENTICATION");
    return env != nullptr && env[0] != '\0';
#else
    return false;
#endif
}

// Overwrite a string's bytes (not optimised away), for a copy of the token made to verify it.
inline void wipe(std::string& text)
{
    volatile char* bytes = text.empty() ? nullptr : &text[0];
    for (std::size_t i = 0; i < text.size(); ++i) {
        bytes[i] = 0;
    }
}

// Overwrite and free the decoded token, clear the block and the flag that announces it.
inline void scrub_authentication_block(CLIENT_BLOCK* client_block)
{
    AUTHENTICATION_BLOCK& block = client_block->authenticationBlock;
    if (block.payload != nullptr) {
        volatile unsigned char* bytes = block.payload;
        for (unsigned int i = 0; i < block.payload_length; ++i) {
            bytes[i] = 0;
        }
        free(block.payload);
    }
    block.payload = nullptr;
    block.payload_length = 0;
    block.authentication_type = 0;
    client_block->clientFlags &= ~static_cast<unsigned int>(CLIENTFLAG_AUTHENTICATE);
}

// Scrubs the block when it goes out of scope, on every way out of the handshake, and leaves later decodes of the
// authentication block discarding their payload.
class AuthBlockScrubGuard
{
  public:
    explicit AuthBlockScrubGuard(CLIENT_BLOCK* client_block) : client_block_(client_block) {}
    AuthBlockScrubGuard(const AuthBlockScrubGuard&) = delete;
    AuthBlockScrubGuard& operator=(const AuthBlockScrubGuard&) = delete;
    ~AuthBlockScrubGuard()
    {
        scrub_authentication_block(client_block_);
        udaDiscardAuthenticationPayload(true);
    }

  private:
    CLIENT_BLOCK* client_block_;
};

} // namespace uda::server
