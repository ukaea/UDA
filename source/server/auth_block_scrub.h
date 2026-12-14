#pragma once

// What the server keeps of the client's bearer token.
//
// Token bytes exist in server memory only between the handshake's decode and the end of the authentication gate, and
// only when authentication is configured. In every other case the payload is read into a scratch buffer and dropped
// (udaDiscardAuthenticationPayload), so that the client block plugins read never holds a replayable credential.

#include <cstdlib>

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
