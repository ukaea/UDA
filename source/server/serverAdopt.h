#pragma once

// Internal to the server (not installed).

// Socket options for the connection the server inherits on fd 0 (serverSocket). Best effort: an
// fd that is not a TCP socket is left alone, and neither the error stack nor errno is touched.
// Replies are several small writes; without TCP_NODELAY the tail waits for the client's delayed ACK.
void serverAdoptConnection();
