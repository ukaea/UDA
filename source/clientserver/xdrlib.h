#pragma once

#ifndef UDA_CLIENTSERVER_XDRLIB_H
#define UDA_CLIENTSERVER_XDRLIB_H

#include "udaStructs.h"
#include "export.h"

#include <rpc/types.h>
#include <rpc/xdr.h>

//-------------------------------------------------------
// XDR Stream Directions

#define XDR_SEND        0
#define XDR_RECEIVE     1
#define XDR_FREE_HEAP   2

#ifdef __APPLE__
#  define xdr_uint64_t xdr_u_int64_t
#endif

//-----------------------------------------------------------------------
// Test version's type passing capability

int protocolVersionTypeTest(int protocolVersion, int type);

// Relabel CAPNP blocks as UDA_TYPE_UNSIGNED_CHAR (same bytes) for peers older than protocol 9
void legacyCapnpFallback(DATA_BLOCK_LIST* data_block_list, int protocolVersion);

// Deprecated, to be removed at the next ABI break (3.0). Nothing in UDA calls it. It states no size for `sp`: a string
// received into a caller's buffer is limited to MAX_STRING_LENGTH characters, and the terminator is written after them.
// Use WrapXDRString (any string, with its limit) or WrapXDRFixedString (a string held in a fixed array) instead.
// The warning is on only when UDA_PLUGIN_DEPRECATION_WARNINGS is defined, as for the deprecated plugin API.
UDA_PLUGIN_DEPRECATED("use WrapXDRString(xdrs, sp, maxlen) or WrapXDRFixedString(xdrs, field, size)")
int wrap_string(XDR* xdrs, char* sp);

int WrapXDRString(XDR* xdrs, const char* sp, int maxlen);

// For a string held in `size` bytes of a structure, with no terminator when it fills them (as a sender may leave it).
// Sends as WrapXDRString does with `maxlen`. Receives up to `maxlen` characters into a scratch buffer and stores at most
// `size` bytes of them, so nothing is written past the field.
int WrapXDRCharRow(XDR* xdrs, char* field, int size, int maxlen);
int WrapXDRFixedString(XDR* xdrs, const char* field, int size);

// Largest bearer token the authentication block carries, in bytes. Enforced on encode
// and decode; the client checks it up front so an oversized token gets a clear error.
#define UDA_MAX_AUTH_PAYLOAD_LENGTH 16384u

bool_t xdr_authentication_block(XDR* xdrs, AUTHENTICATION_BLOCK* str);

// Server only. After the handshake the token has already been verified and the session
// runs on the claims from that verification, so subsequent copies are read off the wire
// and dropped without being allocated or parsed. See the note in xdrlib.cpp.
void udaDiscardAuthenticationPayload(bool discard);
bool_t xdr_meta(XDR* xdrs, DATA_BLOCK* str);
bool_t xdr_securityBlock1(XDR* xdrs, SECURITY_BLOCK* str);
bool_t xdr_securityBlock2(XDR* xdrs, SECURITY_BLOCK* str);
bool_t xdr_client(XDR* xdrs, CLIENT_BLOCK* str, int protocolVersion);
bool_t xdr_server(XDR* xdrs, SERVER_BLOCK* str);
bool_t xdr_server1(XDR* xdrs, SERVER_BLOCK* str, int protocolVersion, int *serverVersion);
bool_t xdr_server2(XDR* xdrs, SERVER_BLOCK* str);
bool_t xdr_request(XDR* xdrs, REQUEST_BLOCK* str, int protocolVersion);
bool_t xdr_request_data(XDR* xdrs, REQUEST_DATA* str, int protocolVersion);
bool_t xdr_putdatablocklist_block(XDR* xdrs, PUTDATA_BLOCK_LIST* str);
bool_t xdr_putdata_block1(XDR* xdrs, PUTDATA_BLOCK* str);
bool_t xdr_putdata_block2(XDR* xdrs, PUTDATA_BLOCK* str);
bool_t xdr_data_block_list(XDR* xdrs, DATA_BLOCK_LIST* str, int protocolVersion);
bool_t xdr_data_block1(XDR* xdrs, DATA_BLOCK* str, int protocolVersion);
bool_t xdr_data_block2(XDR* xdrs, DATA_BLOCK* str, int protocolVersion);
bool_t xdr_data_block3(XDR* xdrs, DATA_BLOCK* str);
bool_t xdr_data_block4(XDR* xdrs, DATA_BLOCK* str);
bool_t xdr_data_dim1(XDR* xdrs, DATA_BLOCK* str);
bool_t xdr_data_dim2(XDR* xdrs, DATA_BLOCK* str);
bool_t xdr_data_dim3(XDR* xdrs, DATA_BLOCK* str);
bool_t xdr_data_dim4(XDR* xdrs, DATA_BLOCK* str);
bool_t xdr_data_object1(XDR* xdrs, DATA_OBJECT* str);
bool_t xdr_data_object2(XDR* xdrs, DATA_OBJECT* str);

//-----------------------------------------------------------------------
// From DATA_SYSTEM Table
bool_t xdr_data_system(XDR* xdrs, DATA_SYSTEM* str);

//-----------------------------------------------------------------------
// From SYSTEM_CONFIG Table
bool_t xdr_system_config(XDR* xdrs, SYSTEM_CONFIG* str);

//-----------------------------------------------------------------------
// From DATA_SOURCE Table
bool_t xdr_data_source(XDR* xdrs, DATA_SOURCE* str);

//-----------------------------------------------------------------------
// From SIGNAL Table
bool_t xdr_signal(XDR* xdrs, SIGNAL* str);

//-----------------------------------------------------------------------
// From SIGNAL_DESC Table
bool_t xdr_signal_desc(XDR* xdrs, SIGNAL_DESC* str);

#endif // UDA_CLIENTSERVER_XDRLIB_H

