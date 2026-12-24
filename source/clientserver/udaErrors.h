#ifndef UDA_CLIENTSERVER_UDAERRORS_H
#define UDA_CLIENTSERVER_UDAERRORS_H

//-------------------------------------------------------
// Request specific errors

#define SIGNAL_ARG_TOO_LONG         18000
#define SOURCE_ARG_TOO_LONG         18001
#define ARCHIVE_NAME_TOO_LONG       18002
#define DEVICE_NAME_TOO_LONG        18003
#define NO_SERVER_SPECIFIED         18004
#define UDA_BATCH_UNSUPPORTED       18006
#define UDA_INVALID_BATCH_ARGUMENT  18007
#define UDA_AMBIGUOUS_LONG          18008   // a LONG array whose sender is too old to say what its values are
#define UDA_INVALID_ERROR_MODEL     18009   // more error model parameters than there can be

//-------------------------------------------------------
// Fatal Server Errors

#define FATAL_ERROR_LOGS    666

//-------------------------------------------------------
// Client Server Conversaton Protocol XDR Errors

#define UDA_PROTOCOL_ERROR_1    1
#define UDA_PROTOCOL_ERROR_2    2
#define UDA_PROTOCOL_ERROR_3    3
#define UDA_PROTOCOL_ERROR_4    4
#define UDA_PROTOCOL_ERROR_5    5
#define UDA_PROTOCOL_ERROR_61   61
#define UDA_PROTOCOL_ERROR_62   62
#define UDA_PROTOCOL_ERROR_63   63
#define UDA_PROTOCOL_ERROR_64   64
#define UDA_PROTOCOL_ERROR_65   65
#define UDA_PROTOCOL_ERROR_7    7
#define UDA_PROTOCOL_ERROR_8    8
#define UDA_PROTOCOL_ERROR_9    9
#define UDA_PROTOCOL_ERROR_10   10
#define UDA_PROTOCOL_ERROR_11   11
#define UDA_PROTOCOL_ERROR_12   12
#define UDA_PROTOCOL_ERROR_13   13
#define UDA_PROTOCOL_ERROR_14   14
#define UDA_PROTOCOL_ERROR_15   15
#define UDA_PROTOCOL_ERROR_16   16
#define UDA_PROTOCOL_ERROR_17   17
#define UDA_PROTOCOL_ERROR_18   18
#define UDA_PROTOCOL_ERROR_19   19
#define UDA_PROTOCOL_ERROR_20   20
#define UDA_PROTOCOL_ERROR_21   21
#define UDA_PROTOCOL_ERROR_22   22
#define UDA_PROTOCOL_ERROR_23   23
#define UDA_PROTOCOL_ERROR_24   24

#define UDA_PROTOCOL_ERROR_1001 1001
#define UDA_PROTOCOL_ERROR_1011 1011
#define UDA_PROTOCOL_ERROR_1012 1012
#define UDA_PROTOCOL_ERROR_1021 1021
#define UDA_PROTOCOL_ERROR_1022 1022
#define UDA_PROTOCOL_ERROR_1031 1031
#define UDA_PROTOCOL_ERROR_1032 1032
#define UDA_PROTOCOL_ERROR_1041 1041
#define UDA_PROTOCOL_ERROR_1042 1042
#define UDA_PROTOCOL_ERROR_1051 1051
#define UDA_PROTOCOL_ERROR_1052 1052
#define UDA_PROTOCOL_ERROR_1061 1061
#define UDA_PROTOCOL_ERROR_1062 1062
#define UDA_PROTOCOL_ERROR_1071 1071
#define UDA_PROTOCOL_ERROR_1072 1072
#define UDA_PROTOCOL_ERROR_1081 1081
#define UDA_PROTOCOL_ERROR_1082 1082
#define UDA_PROTOCOL_ERROR_1091 1091
#define UDA_PROTOCOL_ERROR_1092 1092
#define UDA_PROTOCOL_ERROR_1093 1093
#define UDA_PROTOCOL_ERROR_9999 9999

//-------------------------------------------------------
// Server Side Error Codes

#define MDS_ERROR_CONNECTING_TO_SERVER          1
#define MDS_ERROR_OPENING_TREE                  2
#define MDS_ERROR_ALLOCATING_HEAP_TDI_RANK      3
#define MDS_ERROR_MDSVALUE_RANK                 4
#define MDS_ERROR_ALLOCATING_HEAP_TDI_SIZE      5
#define MDS_ERROR_MDSVALUE_SIZE                 6
#define MDS_ERROR_ALLOCATING_HEAP_DATA_BLOCK    7
#define MDS_ERROR_MDSVALUE_DATA                 8
#define MDS_ERROR_ALLOCATING_HEAP_TDI_LEN_UNITS 9
#define MDS_ERROR_MDSVALUE_LEN_UNITS            10
#define MDS_ERROR_UNITS_LENGTH_TOO_LARGE        11
#define MDS_ERROR_ALLOCATING_HEAP_TDI_UNITS     12
#define MDS_ERROR_ALLOCATING_HEAP_UNITS         13
#define MDS_ERROR_MDSVALUE_UNITS                14
#define MDS_ERROR_READING_DIMENSIONAL_DATA      15
#define MDS_ERROR_MDSVALUE_TYPE                 16

#define MDS_ERROR_DIM_DIMENSION_NUMBER_EXCEEDED     17
#define MDS_ERROR_DIM_ALLOCATING_HEAP_TDI_SIZE      18
#define MDS_ERROR_DIM_MDSVALUE_SIZE                 19
#define MDS_ERROR_DIM_ALLOCATING_HEAP_DATA_BLOCK    20
#define MDS_ERROR_DIM_ALLOCATING_HEAP_TDI_DIM_OF    21
#define MDS_ERROR_DIM_MDSVALUE_DATA                 22
#define MDS_ERROR_DIM_ALLOCATING_HEAP_TDI_LEN_UNITS 23
#define MDS_ERROR_DIM_MDSVALUE_LEN_UNITS            24
#define MDS_ERROR_DIM_UNITS_LENGTH_TOO_LARGE        25
#define MDS_ERROR_DIM_ALLOCATING_HEAP_TDI_UNITS     26
#define MDS_ERROR_DIM_ALLOCATING_HEAP_DIM_UNITS     27
#define MDS_ERROR_DIM_MDSVALUE_UNITS                28

#define MDS_SERVER_NOT_RESPONDING           30
#define MDS_SERVER_NOT_KNOWN                31
#define MDS_SERVER_PING_TEST_PROBLEM        32

#define UNCOMPRESS_ALLOCATING_HEAP          40
#define UNKNOWN_DATA_TYPE                   41
#define ERROR_ALLOCATING_HEAP               42
#define ERROR_ALLOCATING_META_DATA_HEAP     43
#define UNCOMPRESS_INVALID_MODEL            44      // Compression model inconsistent with the dimension length
#define UNCOMPRESS_UNKNOWN_METHOD           45

//-------------------------------------------------------
#define MDS_ERROR_READING_SERVER_NAME           50
#define MDS_ERROR_RETURNING_RANK                51
#define MDS_ERROR_DATA_ARRAY_SIZE               52
#define MDS_ERROR_XDR_ENDOFRECORD               53
#define MDS_ERROR_RETURNING_DATA_UNITS          54
#define MDS_ERROR_RETURNING_DATA_VALUES         55
#define MDS_ERROR_DIMENSION_ARRAY_SIZE          56
#define MDS_ERROR_RETURNING_DIMENSION_UNITS     57
#define MDS_ERROR_RETURNING_DIMENSION_VALUES    58

//-------------------------------------------------------

#define IDA_CLIENT_FILE_NAME_TOO_LONG           100
#define IDA_CLIENT_SIGNAL_NAME_TOO_LONG         101
#define IDA_ERROR_OPENING_FILE                  102
#define IDA_ERROR_IDENTIFYING_ITEM              103
#define IDA_ERROR_READING_DATA                  104
#define IDA_ERROR_RETURNING_RANK                105
#define IDA_ERROR_DATA_ARRAY_SIZE               106
#define IDA_ERROR_XDR_ENDOFRECORD               107
#define IDA_ERROR_ALLOCATING_HEAP               108
#define IDA_ERROR_RETURNING_DATA_UNITS          109
#define IDA_ERROR_RETURNING_DATA_VALUES         110
#define IDA_ERROR_DIMENSION_ARRAY_SIZE          111
#define IDA_ERROR_RETURNING_DIMENSION_UNITS     112
#define IDA_ERROR_RETURNING_DIMENSION_VALUES    113

//-------------------------------------------------------
// Authentication and TLS error codes
// Named subject first, then problem. Each bearer-token code has an audit reason with the
// same suffix in refused_requests.log (UDA_AUTH_ERR_TOKEN_EXPIRED <-> OIDC_TOKEN_EXPIRED).

#define UDA_AUTH_ERR_TOKEN_MISSING              700
#define UDA_AUTH_ERR_CONFIG_INVALID             701
#define UDA_AUTH_ERR_DISCOVERY_FAILED           702
#define UDA_AUTH_ERR_JWKS_FETCH_FAILED          703
#define UDA_AUTH_ERR_TOKEN_INVALID              704
#define UDA_AUTH_ERR_CLAIM_POLICY_FAILED        705
// 706-708 distinguish the three token rejections an operator can act on, and which
// would otherwise be reported as an invalid token (704).
#define UDA_AUTH_ERR_TOKEN_EXPIRED              706
#define UDA_AUTH_ERR_TOKEN_BAD_ISSUER           707
#define UDA_AUTH_ERR_TOKEN_BAD_AUDIENCE         708
// The identity provider could not be reached, or answered with a server error (5xx). Not
// the client's fault and not a configuration error: every client is refused until the IdP
// is back. Distinct from 702/703, which mean the IdP answered with something unusable.
#define UDA_AUTH_ERR_IDP_UNREACHABLE            709

#define UDA_TLS_ERR_CONFIG_INVALID              710
#define UDA_TLS_ERR_HANDSHAKE_FAILED            711
#define UDA_TLS_ERR_HOSTNAME_MISMATCH           712

// A structure with an unsigned long long field, which UDA does not transfer to or from macOS
#define UDA_STRUCTURE_ERR_REFUSED               720

#endif // UDA_CLIENTSERVER_UDAERRORS_H
