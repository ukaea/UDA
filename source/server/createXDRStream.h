#pragma once

#ifndef UDA_SERVER_CREATEXDRSTREAM_H
#define UDA_SERVER_CREATEXDRSTREAM_H

#include <utility>
#include <rpc/rpc.h>

#include <clientserver/export.h>

struct IoData {
    int* server_tot_block_time;
    int* server_timeout;
};

class ServerXdrStreams {
public:
    ServerXdrStreams() = default;
    ~ServerXdrStreams();

    ServerXdrStreams(const ServerXdrStreams&) = delete;
    ServerXdrStreams& operator=(const ServerXdrStreams&) = delete;

    bool open(IoData* io_data);
    void close();
    XDR* input() { return &input_; }
    XDR* output() { return &output_; }

private:
    XDR input_{};
    XDR output_{};
};

std::pair<XDR*, XDR*> serverCreateXDRStream(IoData* io_data);

#endif // UDA_SERVER_CREATEXDRSTREAM_H
