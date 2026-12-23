#include "writer.h"

#include <cerrno>
#include <climits>
#include <cstring>

#include <logging/logging.h>
#include <clientserver/socketIO.h>
#include <clientserver/udaDefines.h>

#include "createXDRStream.h"
#include "handshake_deadline.h"

#if !defined(__GNUC__)
#  include <io.h>
#  define read _read
#  define write _write
#endif

int serverSocket = 0;

// The server is one process per connection, so one flag covers the connection.
static bool g_received_any_bytes = false;

void serverNoteBytesReceived()
{
    g_received_any_bytes = true;
}

bool serverReceivedAnyBytes()
{
    return g_received_any_bytes;
}

// Unused since 2.10 (the waits below use poll()); kept, with their declarations in writer.h, for API/ABI compatibility.
void setSelectParms(int fd, fd_set* rfds, struct timeval* tv, int* server_tot_block_time)
{
    FD_ZERO(rfds);    // Initialise the File Descriptor set
    FD_SET(fd, rfds);    // Identify the Socket in the FD set
    tv->tv_sec = 0;
    tv->tv_usec = MIN_BLOCK_TIME;    // minimum wait microsecs (1ms)
    *server_tot_block_time = 0;
}

// Unused since 2.10: kept for API/ABI compatibility
void updateSelectParms(int fd, fd_set* rfds, struct timeval* tv, int server_tot_block_time)
{
    FD_ZERO(rfds);
    FD_SET(fd, rfds);
    if (server_tot_block_time < MAXBLOCK) {
        tv->tv_sec = 0;
        tv->tv_usec = MIN_BLOCK_TIME;    // minimum wait (1ms)
    } else {
        tv->tv_sec = 0;
        tv->tv_usec = MAX_BLOCK_TIME;    // maximum wait (10ms)
    }
}

// Wait for the client's socket, up to the idle limit. server_timeout is supplied by the client, so 1000 * seconds is
// clamped. The limit applies to this wait alone: server_tot_block_time is set to the time this wait took
// (monotonic), starting again from zero on every call, so a long transfer made of short waits is never cut off.
// Returns true if the socket is ready.
// During the handshake its deadline applies instead: the whole handshake shares it, however many waits it takes.
bool serverWaitForClient(int fd, bool for_write, IoData* io_data)
{
    if (uda::server::handshakeDeadlineActive()) {
        const long long begun = udaMonotonicMs();
        const int ready = uda::server::handshakeWait(fd, for_write);
        *io_data->server_tot_block_time = static_cast<int>(udaMonotonicMs() - begun);
        return ready == UDA_WAIT_READY;    // the caller reports a timeout: it knows what the handshake was waiting for
    }

    const long long limit = udaIdleLimitMs(*io_data->server_timeout);
    const long long start = udaMonotonicMs();
    const int status = for_write ? udaWaitWritable(fd, limit) : udaWaitReadable(fd, limit);
    const long long waited = udaMonotonicMs() - start;
    // On a timeout the total is strictly more than the limit, which is what the code that decides why the server is
    // closing (sleepServer, the shut-down log) tests for
    const long long total = status == UDA_WAIT_TIMEOUT && waited <= limit ? limit + 1 : waited;
    *io_data->server_tot_block_time = total > INT_MAX ? INT_MAX : static_cast<int>(total);

    if (status == UDA_WAIT_TIMEOUT) {
        UDA_LOG(UDA_LOG_DEBUG, "Total %s Wait Time Exceeds Lifetime Limit = %lld (ms). Closing server down.\n",
                for_write ? "Write" : "Read", limit);
    } else if (status == UDA_WAIT_ERROR) {
        UDA_LOG(UDA_LOG_DEBUG, "Waiting for the client socket failed: %s. Closing server down.\n", strerror(errno));
    }
    return status == UDA_WAIT_READY;
}

int server_read(void* iohandle, char* buf, int count)
{
    int rc = 0;
    auto io_data = reinterpret_cast<IoData*>(iohandle);

    do {
        // Block until there is something to read, or the idle limit is reached: no periodic wake-ups

        if (!serverWaitForClient(serverSocket, false, io_data)) {
            return -1;
        }

        // Read from it, checking for EINTR, as happens if called from IDL

        while (((rc = (int)read(serverSocket, buf, count)) == -1) && (errno == EINTR)) {}

        // The socket is non-blocking during the handshake: wait again if there was nothing to read after all
    } while (rc == -1 && (errno == EAGAIN || errno == EWOULDBLOCK));

    // As we have waited to be told that there is data to be read, if nothing
    // arrives, then there must be an error

    if (!rc) {
        rc = -1;
    } else if (rc > 0) {
        serverNoteBytesReceived();
    }

    return rc;
}

// Write all of it within the handshake deadline: the socket is non-blocking, so a peer that does not read cannot hold it
static int write_during_handshake(IoData* io_data, const char* buf, int count)
{
    int sent = 0;
    while (sent < count) {
        if (!serverWaitForClient(serverSocket, true, io_data)) {
            return -1;
        }
        const int rc = static_cast<int>(write(serverSocket, buf + sent, count - sent));
        if (rc > 0) {
            sent += rc;
        } else if (rc == 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) {
            return -1;
        }
    }
    return count;
}

int server_write(void* iohandle, char* buf, int count)
{
    // This routine is only called when there is something to write back to the Client

    auto io_data = reinterpret_cast<IoData*>(iohandle);

    if (uda::server::handshakeDeadlineActive()) {
        return write_during_handshake(io_data, buf, count);
    }

    // Block until the socket is ready to write to the client, within the same idle limit

    if (!serverWaitForClient(serverSocket, true, io_data)) {
        return -1;
    }

    // Write all of it, continuing after a short write and when interrupted, as happens if called from IDL

    return udaWriteAll(serverSocket, buf, count);
}
