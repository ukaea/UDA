#ifndef UDA_H
#define UDA_H

#include <clientserver/udaTypes.h>
#include <clientserver/initStructs.h>

#ifdef UDA_CLIENT2
#  error "client2 is not built or installed in UDA 2.10: do not define UDA_CLIENT2"
#else
#  include <client/udaGetAPI.h>
#  include <client/udaPutAPI.h>
#  include <client/accAPI.h>
#  include <client/udaClient.h>
#  include <client/legacy_client.h>
#  include <client/legacy_accAPI.h>
#endif

#endif // UDA_H
