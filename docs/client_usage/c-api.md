---
layout: default
title: The C API
nav_order: 2
parent: Using the UDA client
has_children: true
---

# Making requests with the C API
{:.no_toc}

## Contents
{:.no_toc}
1. TOC
{:toc}

## A complete program

```c
#include <stdio.h>
#include <stdlib.h>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>

int main(int argc, char** argv)
{
    /* Server from the command line, otherwise from UDA_HOST / UDA_PORT */
    if (argc == 3) {
        putIdamServer(argv[1], atoi(argv[2]));
    }

    int handle = idamGetAPI("help::version()", "");
    if (handle < 0 || getIdamErrorCode(handle) != 0) {
        fprintf(stderr, "UDA error %d: %s\n", getIdamErrorCode(handle), getIdamErrorMsg(handle));
        return 1;
    }
    printf("server version: %s\n", getIdamData(handle));
    udaFree(handle);
    return 0;
}
```

Build it against an installed UDA with pkg-config, or with CMake:

```sh
export PKG_CONFIG_PATH=<prefix>/lib/pkgconfig:$PKG_CONFIG_PATH      # only if UDA is not in a system prefix
cc hello.c -o hello $(pkg-config --cflags --libs uda-client)
export LD_LIBRARY_PATH=<prefix>/lib:$LD_LIBRARY_PATH                # DYLD_LIBRARY_PATH on macOS
./hello uda.example.org 56565
```

The library directory is `<prefix>/lib` in most layouts; some use `lib64` or a multiarch directory such as `lib/x86_64-linux-gnu`. See [Consuming UDA]({{ '/client_installation/consume/' | relative_url }}).

```
server version: 2.10.0
```

```cmake
find_package(UDA CONFIG REQUIRED COMPONENTS ClientShared)
add_executable(hello hello.c)
target_link_libraries(hello PRIVATE UDA::client_shared)
```

Configure with `-DCMAKE_PREFIX_PATH=<prefix>`; `test/consumer` in the source tree is a complete consumer
project. A prefix that is not a system location needs the library path set to run the program (on macOS it
fails with `Library not loaded: @rpath/libuda_client.2.10.dylib` without `DYLD_LIBRARY_PATH`). On Linux
the pkg-config file also lists `libtirpc` in `Requires` when UDA was built with it, so its flags are added for you. For installing UDA see
[Client installation]({{ '/client_installation/' | relative_url }}).

`help::version()` is answered by the HELP plugin, which every default server registers.

### Numeric data

The next program reads a numeric signal and its dimension. It uses the TESTPLUGIN test plugin, which a default
server does not register (the request would fail with `Error locating data plugin`). An administrator enables it by
pointing `UDA_PLUGIN_CONFIG` at `udaPlugins.test.conf`, or with `install_plugin install TESTPLUGIN` (see
[Server installation: packages]({{ '/server_installation/packages/' | relative_url }})).

```c
#include <stdio.h>
#include <stdlib.h>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>

int main(int argc, char** argv)
{
    /* Server from the command line, otherwise from UDA_HOST / UDA_PORT */
    if (argc == 3) {
        putIdamServer(argv[1], atoi(argv[2]));
    }

    int handle = idamGetAPI("testplugin::array1dtest()", "");
    if (handle < 0 || getIdamErrorCode(handle) != 0) {
        fprintf(stderr, "UDA error %d: %s\n", getIdamErrorCode(handle), getIdamErrorMsg(handle));
        return 1;
    }

    int rank = getIdamRank(handle);
    int n = getIdamDataNum(handle);
    printf("rank %d, %d points, type id %d\n", rank, n, getIdamDataType(handle));
    printf("label '%s', units '%s'\n", getIdamDataLabel(handle), getIdamDataUnits(handle));

    /* getIdamDoubleData converts to double whatever the stored type; the buffer is the caller's */
    double* data = malloc(n * sizeof(double));
    getIdamDoubleData(handle, data);
    printf("data[0..2] = %g %g %g\n", data[0], data[1], data[2]);
    free(data);

    int dim_n = getIdamDimNum(handle, 0);
    double* axis = malloc(dim_n * sizeof(double));
    getIdamDoubleDimData(handle, 0, axis);
    printf("dim 0: %d points, '%s' [%s], axis[99] = %g\n", dim_n, getIdamDimLabel(handle, 0),
           getIdamDimUnits(handle, 0), axis[dim_n - 1]);
    free(axis);

    udaFree(handle);
    return 0;
}
```

Build it the same way (`cc get_signal.c -o get_signal $(pkg-config --cflags --libs uda-client)`). Output:

```
rank 1, 100 points, type id 7
label '', units ''
data[0..2] = 0 1 2
dim 0: 100 points, '' [], axis[99] = 99
```

`udaClient.h` includes `<rpc/rpc.h>`, so the RPC/XDR headers must be available where you compile (on
Linux, from libtirpc).

## More

- [Results, errors and threads]({{ '/client_usage/c-api/results-and-errors/' | relative_url }}): the request pattern, reading a result, several requests, options and threads, sending data.
- [Request syntax]({{ '/client_usage/requests/' | relative_url }}), [Client options]({{ '/client_usage/options/' | relative_url }}), [Batch requests]({{ '/client_usage/batch/' | relative_url }}), [Cancelling requests]({{ '/client_usage/cancelling/' | relative_url }}).
