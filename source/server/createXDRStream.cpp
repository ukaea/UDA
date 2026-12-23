#include "createXDRStream.h"

#include <server/udaServer.h>

#include "writer.h"

#if !defined(FATCLIENT) && defined(SSLAUTHENTICATION)
#include <authentication/udaServerSSL.h>
#endif

static void createRecordStreams(XDR* server_input, XDR* server_output, IoData* io_data)
{
#if !defined(FATCLIENT) && defined(SSLAUTHENTICATION)
    if (getUdaServerSSLDisabled()) {
#if defined (__APPLE__) || defined(__TIRPC__) || defined(_WIN32)
       xdrrec_create( server_output, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, io_data,
                      reinterpret_cast<int (*)(void *, void *, int)>(server_read),
                      reinterpret_cast<int (*)(void *, void *, int)>(server_write));

       xdrrec_create( server_input, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, io_data,
                      reinterpret_cast<int (*)(void *, void *, int)>(server_read),
                      reinterpret_cast<int (*)(void *, void *, int)>(server_write));
#else
       xdrrec_create( server_output, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, (char*)io_data,
                      reinterpret_cast<int (*)(char *, char *, int)>(server_read),
                      reinterpret_cast<int (*)(char *, char *, int)>(server_write));

       xdrrec_create( server_input, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, (char*)io_data,
                      reinterpret_cast<int (*)(char *, char *, int)>(server_read),
                      reinterpret_cast<int (*)(char *, char *, int)>(server_write));
#endif     
    } else { 
#if defined (__APPLE__) || defined(__TIRPC__) || defined(_WIN32)
       xdrrec_create( server_output, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, io_data,
                      reinterpret_cast<int (*)(void *, void *, int)>(readUdaServerSSL),
                      reinterpret_cast<int (*)(void *, void *, int)>(writeUdaServerSSL));

       xdrrec_create( server_input, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, io_data,
                      reinterpret_cast<int (*)(void *, void *, int)>(readUdaServerSSL),
                      reinterpret_cast<int (*)(void *, void *, int)>(writeUdaServerSSL));
#else
       xdrrec_create( server_output, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, (char*)io_data,
                      reinterpret_cast<int (*)(char *, char *, int)>(readUdaServerSSL),
                      reinterpret_cast<int (*)(char *, char *, int)>(writeUdaServerSSL));

       xdrrec_create( server_input, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, (char*)io_data,
                      reinterpret_cast<int (*)(char *, char *, int)>(readUdaServerSSL),
                      reinterpret_cast<int (*)(char *, char *, int)>(writeUdaServerSSL));
#endif
    }
#else // SSLAUTHENTICATION

#if defined (__APPLE__) || defined(__TIRPC__) || defined(_WIN32)
    xdrrec_create(server_output, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, io_data,
                  reinterpret_cast<int (*)(void*, void*, int)>(server_read),
                  reinterpret_cast<int (*)(void*, void*, int)>(server_write));

    xdrrec_create(server_input, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, io_data,
                  reinterpret_cast<int (*)(void*, void*, int)>(server_read),
                  reinterpret_cast<int (*)(void*, void*, int)>(server_write));
#else
    xdrrec_create(server_output, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, (char*)io_data,
                  reinterpret_cast<int (*)(char *, char *, int)>(server_read),
                  reinterpret_cast<int (*)(char *, char *, int)>(server_write));

    xdrrec_create(server_input, DB_READ_BLOCK_SIZE, DB_WRITE_BLOCK_SIZE, (char*)io_data,
                  reinterpret_cast<int (*)(char *, char *, int)>(server_read),
                  reinterpret_cast<int (*)(char *, char *, int)>(server_write));
#endif

#endif   // SSLAUTHENTICATION

    server_input->x_op = XDR_DECODE;
    server_output->x_op = XDR_ENCODE;
}

static void destroyRecordStream(XDR& stream)
{
    if (stream.x_ops != nullptr) {
        xdr_destroy(&stream);
        stream = {};
    }
}

ServerXdrStreams::~ServerXdrStreams()
{
    close();
}

bool ServerXdrStreams::open(IoData* io_data)
{
    if (input_.x_ops != nullptr || output_.x_ops != nullptr) {
        return false; // already open: close() first
    }
    createRecordStreams(&input_, &output_, io_data);
    if (input_.x_ops == nullptr || output_.x_ops == nullptr) {
        close();
        return false;
    }
    return true;
}

void ServerXdrStreams::close()
{
    destroyRecordStream(input_);
    destroyRecordStream(output_);
}

std::pair<XDR*, XDR*> serverCreateXDRStream(IoData* io_data)
{
    static XDR server_input = {};
    static XDR server_output = {};

    server_output.x_ops = nullptr;
    server_input.x_ops = nullptr;
    createRecordStreams(&server_input, &server_output, io_data);
    return {&server_input, &server_output};
}
