---
layout: default
title: Run and call the plugin
parent: Creating a UDA plugin
nav_order: 2
---

# Run and call the plugin

Continues from [Your first plugin]({{ '/plugins/quickstart/' | relative_url }}): the plugin is installed and registered.

## Run a server and call it

A production server is started per connection by xinetd, systemd or launchd
([Server installation]({{ '/server_installation/' | relative_url }})). For a quick test, this listener (not for production), saved as `listen.py`, does the same
for one local port:

```python
import socket, subprocess, sys
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", int(sys.argv[1]))); s.listen(5)
while True:
    c, _ = s.accept()
    subprocess.Popen([sys.argv[2]], stdin=c.fileno(), stdout=c.fileno()); c.close()
```

```sh
python3 listen.py 56781 $UDA_PREFIX/etc/udaserver.sh &
export DYLD_LIBRARY_PATH=$UDA_PREFIX/lib     # LD_LIBRARY_PATH on Linux; "lib" is the library directory of your layout
$UDA_PREFIX/bin/uda_cli -p 56781 --request "DEMO::add(a=2,b=40)" --source ""
```

```
request: DEMO::add(a=2,b=40)
42
```

Other requests: `DEMO::help()` returns `DEMO::add(a=,b=), DEMO::ramp(n=)`; `DEMO::ramp(n=4)` returns
`[0, 0.5, 1, 1.5]`; `DEMO::add(a=1)` fails with `UDA error: [demoPlugin]: Required argument 'b' not given`.

## Call it from C

`call.c`, built and run with the commands below (`pkg-config` finds UDA through `PKG_CONFIG_PATH`; the directory is
`lib/pkgconfig`, or `<libdir>/pkgconfig` where the layout uses another library directory, such as `lib/x86_64-linux-gnu` on Debian and Ubuntu):

```sh
export PKG_CONFIG_PATH=$UDA_PREFIX/lib/pkgconfig
cc call.c $(pkg-config --cflags --libs uda-client) -o call
UDA_HOST=localhost UDA_PORT=56781 ./call
```


```c
#include <stdio.h>
#include <client/udaClient.h>
#include <client/udaGetAPI.h>
#include <client/accAPI.h>

int main(void)
{
    int handle = idamGetAPI("DEMO::ramp(n=4)", "");
    if (getIdamErrorCode(handle) != 0) {
        fprintf(stderr, "error %d: %s\n", getIdamErrorCode(handle), getIdamErrorMsg(handle));
        udaFreeAll();
        return 1;
    }
    const double* data = (const double*)getIdamData(handle);
    for (int i = 0; i < getIdamDataNum(handle); ++i) {
        printf("%g\n", data[i]);
    }
    udaFree(handle);
    udaFreeAll();       // tells the server the client is closing
    return 0;
}
```

It prints `0`, `0.5`, `1`, `1.5`. With `n=0` the plugin's error reaches the client intact:
`error 1003: Argument 'n' must be a positive integer`.

## What to notice

- The plugin answers `reset`: the server calls every loaded plugin with `reset` when it cleans up. Without
  that branch the server log gets an `Unknown function 'reset'` error on every connection.
- Function and argument names are matched without regard to case (`demo::add(A=1,B=2)` returns 3).
- The plugin returns the error code it raised, and the client sees the same code.
- `uda_cli` is built with the C++ wrapper: it is absent from a build with `NO_WRAPPERS` or `NO_CXX_WRAPPER`.
- `call.c` calls `udaFreeAll()` so the client tells the server it is closing. Without it (as with `uda_cli`) the
  server's `Error.log` gets `[handleRequest] [Protocol 10 Error (Receiving Client Block)]` when the connection ends.
- On Linux the library is `libdemo_plugin.so`; the registration line and messages on these pages show the macOS `.dylib`.

Next: [Arguments and returning data]({{ '/plugins/arguments-and-data/' | relative_url }}).
