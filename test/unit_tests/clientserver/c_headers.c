/* The installed client headers are included from C (the java and idl wrappers). This file only has to compile: a
 * C++-only construct in a public header (an include such as <vector>, a reference, a default argument) breaks it. */

#include <uda.h>
#include <client/accAPI.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>
#include <client/udaPutAPI.h>

int uda_c_headers_compile_check(void)
{
    UDA_BATCH_ERROR failure;
    UDA_BATCH_ITEM item;
    const char* signal = "";
    const char* source = "";
    return idamGetBatchAPIEx(&signal, &source, 1, UDA_BATCH_RAISE, &item, &failure);
}
