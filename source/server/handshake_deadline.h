#pragma once

// Internal to the server (not installed).
//
// The handshake deadline: one absolute time limit, on the monotonic clock, from the start of the server process (one per
// connection, started when it is accepted) until the server block has been sent. It covers the TLS negotiation, the
// client block, the token check and the server block, on TLS and plain connections. Bytes from the peer do not extend it.
//
// While it runs the client's socket is non-blocking, so that no read or write, OpenSSL's included, can block for longer
// than the time left: every wait goes through handshakeWait() (serverWaitForClient() uses it too). Once it has ended, the
// socket is as it was and only the idle limit applies. A process that never starts one (a fat client, a test) has no
// deadline. The server is one process per connection, so there is one deadline.
//
// A call that cannot be given a time limit (a name lookup inside libcurl, a plugin's initialisation) could still outlast
// it, so there is a backstop: SIGALRM, HANDSHAKE_BACKSTOP_SECONDS after the deadline, ends the process wherever it is,
// with a line on standard error and the exit status HANDSHAKE_BACKSTOP_EXIT. There is no refusal record then.

#include <csignal>
#include <string>

namespace uda::server {

constexpr int HANDSHAKE_BACKSTOP_SECONDS = 2;
#ifndef _WIN32
constexpr int HANDSHAKE_BACKSTOP_EXIT = 128 + SIGALRM;
#endif

// Start the deadline for the connection on fd: `seconds` after start_ms (udaMonotonicMs())
void startHandshakeDeadline(int fd, long long start_ms, int seconds);

// The handshake is complete: no deadline from here on
void endHandshakeDeadline();

bool handshakeDeadlineActive();
bool handshakeDeadlineExpired();

// Milliseconds left, 0 once expired, or -1 when there is no deadline
long long handshakeRemainingMs();

// Wait until fd is readable (or writable) or the deadline passes: a UDA_WAIT_* value (clientserver/socketIO.h). An
// expired deadline is a timeout even if fd is ready, so a peer that never stops sending is cut off too.
int handshakeWait(int fd, bool for_write);

// "handshake not completed within N s (<doing>)", for the log and the refusal record
std::string handshakeTimeoutMessage(const std::string& doing);

} // namespace uda::server
