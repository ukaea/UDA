#pragma once

#include <clientserver/parseXML.h>
#include <clientserver/udaStructs.h>
#include <clientserver/socketStructs.h>
#include <structures/genStructs.h>
#include <plugins/pluginStructs.h>

// claims.h (installed with this header) includes <nlohmann/json.hpp>: a program that includes this header needs the
// nlohmann/json headers (nlohmann-json3-dev, nlohmann-json-devel or json-devel). udaGetData() takes the verified token
// claims, which are nlohmann::json, by reference.
#include "authentication/claims.h"

int udaGetData(int* depth, REQUEST_DATA* request_data, CLIENT_BLOCK client_block,
               DATA_BLOCK* data_block, DATA_SOURCE* data_source, SIGNAL* signal_rec, SIGNAL_DESC* signal_desc,
               ACTIONS* actions_desc, ACTIONS* actions_sig, const PLUGINLIST* pluginlist,
               LOGMALLOCLIST* logmalloclist, USERDEFINEDTYPELIST* userdefinedtypelist, SOCKETLIST* socket_list,
               int protocolVersion, const uda::authentication::PayloadType& auth_payload);
