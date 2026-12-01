#ifndef UDA_CLIENT_UDAGETAPI_H
#define UDA_CLIENT_UDAGETAPI_H

#include <clientserver/export.h>
#include <clientserver/udaDefines.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef FATCLIENT
#  define idamGetAPI idamGetAPIFat
#  define idamGetBatchAPI idamGetBatchAPIFat
#  define idamGetAPIWithHost idamGetAPIWithHostFat
#  define idamGetBatchAPIWithHost idamGetBatchAPIWithHostFat
#  define idamGetBatchAPIEx idamGetBatchAPIExFat
#  define idamGetBatchAPIExWithHost idamGetBatchAPIExWithHostFat
#endif

LIBRARY_API int idamGetAPI(const char *data_object, const char *data_source);
LIBRARY_API int idamGetBatchAPI(const char** uda_signals, const char** sources, int count, int* handles);
LIBRARY_API int idamGetAPIWithHost(const char *data_object, const char *data_source, const char *host, int port);
LIBRARY_API int idamGetBatchAPIWithHost(const char** uda_signals, const char** sources, int count, int* handles, const char* host, int port);

typedef enum UdaBatchErrorPolicy {
    UDA_BATCH_RAISE = 0,
    UDA_BATCH_COLLECT = 1
} UDA_BATCH_ERROR_POLICY;

typedef struct UdaBatchError {
    int index;  // Original input index. -1 identifies a call-wide error.
    int code;
    char message[STRING_LENGTH];
} UDA_BATCH_ERROR;

typedef struct UdaBatchItem {
    int handle;  // Free successful handles with udaFree. Failed items have handle -1.
    UDA_BATCH_ERROR error;
} UDA_BATCH_ITEM;

// Items follow input order. A zero return indicates a complete reply, including
// an all-failed collect reply. On error, all item handles are -1 and the optional
// failure output describes the error. Collect and per-result batch metadata require
// protocol version 11 or newer.
LIBRARY_API int idamGetBatchAPIEx(const char** signals, const char** sources, int count,
                                UDA_BATCH_ERROR_POLICY policy, UDA_BATCH_ITEM* items, UDA_BATCH_ERROR* failure);
LIBRARY_API int idamGetBatchAPIExWithHost(const char** signals, const char** sources, int count,
                                        UDA_BATCH_ERROR_POLICY policy, UDA_BATCH_ITEM* items,
                                        UDA_BATCH_ERROR* failure, const char* host, int port);

#ifdef __cplusplus
}
#endif

#endif // UDA_CLIENT_UDAGETAPI_H

