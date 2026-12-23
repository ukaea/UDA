#pragma once

#ifndef UDA_SERVER_WRITER_H
#define UDA_SERVER_WRITER_H

#if defined(__GNUC__)
#  include <unistd.h>
#endif
#include <fcntl.h>

#ifdef _WIN32
#  include <winsock2.h> // must be included before connection.h to avoid macro redefinition in rpc/types.h
#else
#  include <sys/select.h>
#endif

#include <clientserver/export.h>

#define MIN_BLOCK_TIME    1000
#define MAX_BLOCK_TIME    10000

// Unused since 2.10: the server's socket waits use poll() (clientserver/socketIO.h). Kept for API/ABI compatibility.
void setSelectParms(int fd, fd_set* rfds, struct timeval* tv, int* server_tot_block_time);
void updateSelectParms(int fd, fd_set* rfds, struct timeval* tv, int server_tot_block_time);

struct IoData;

// Wait until the client's socket is readable (or writable), up to the idle limit *io_data->server_timeout seconds. The
// limit is for this wait alone; *io_data->server_tot_block_time is left holding how long it took (ms). False on
// timeout or failure. During the handshake its deadline (server/handshake_deadline.h) applies instead of the idle limit.
bool serverWaitForClient(int fd, bool for_write, IoData* io_data);

int server_write(void* iohandle, char* buf, int count);

// Read what the client has sent, waiting for it up to the idle limit; a hang-up or a timeout returns -1.
int server_read(void* iohandle, char* buf, int count);

// Whether any bytes have arrived from the client on this connection, through server_read or
// the TLS reader. A client that hangs up without sending anything (a TCP health check, or a
// client that decides not to send its token) is not a malformed request, and is not recorded
// as a refusal.
void serverNoteBytesReceived();
bool serverReceivedAnyBytes();

#endif // UDA_SERVER_WRITER_H
