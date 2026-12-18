---
layout: default
title: Your first plugin
parent: Creating a UDA plugin
nav_order: 1
---

# Your first plugin

A complete plugin built outside the UDA source tree against an installed UDA, loaded by a
server, and called from a client. It needs UDA 2.10 or later. Library file names below are the macOS ones; on Linux
they end in `.so`.

## The code

`demo.cpp`:

```cpp
#include <plugins/udaPlugin.h>

#include <cstring>
#include <vector>

extern "C" UDA_PLUGIN_API int demoPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    // Refuse an interface newer than this plugin was written for
    if (plugin_interface->interfaceVersion > UDA_PLUGIN_REGISTERED_INTERFACE_VERSION) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Plugin interface version unknown to the DEMO plugin");
    }

    const char* function = plugin_interface->request_data->function;
    const NAMEVALUELIST* args = &plugin_interface->request_data->nameValueList;
    DATA_BLOCK* data_block = plugin_interface->data_block;

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "DEMO::%s called\n", function);

    // The server calls every loaded plugin with "reset" when it cleans up: nothing to free here
    if (std::strcmp(function, "reset") == 0) {
        return 0;
    }

    if (std::strcmp(function, "help") == 0) {
        return setReturnDataString(data_block, "DEMO::add(a=,b=), DEMO::ramp(n=)", "help");
    }

    if (std::strcmp(function, "add") == 0) {
        int a = 0;
        int b = 0;
        if (!findIntValue(args, &a, "a")) {
            UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, 1001, "Required argument 'a' not given");
        }
        if (!findIntValue(args, &b, "b")) {
            UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, 1002, "Required argument 'b' not given");
        }
        return setReturnDataIntScalar(data_block, a + b, "a + b");
    }

    if (std::strcmp(function, "ramp") == 0) {
        int n = 0;
        if (!findIntValue(args, &n, "n") || n < 1) {
            UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, 1003, "Argument 'n' must be a positive integer");
        }
        std::vector<double> values(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            values[static_cast<size_t>(i)] = 0.5 * i;
        }
        size_t shape[1] = {static_cast<size_t>(n)};
        return setReturnDataDoubleArray(data_block, values.data(), 1, shape, "0.5 * index");
    }

    UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, 1004, "Unknown function requested");
}
```

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.12)
project(demo_uda_plugin LANGUAGES CXX)

find_package(UDA CONFIG REQUIRED COMPONENTS Plugin)

uda_plugin(
  NAME DEMO
  LIBNAME demo_plugin
  ENTRY_FUNC demoPlugin
  INTERFACE_VERSION 2
  SOURCES demo.cpp
  DESCRIPTION "Demo out-of-tree UDA plugin"
  EXAMPLE "DEMO::add(a=1,b=2)"
)
```

Do not name a plugin after a keyword of `uda_plugin()` (`NAME`, `TYPE`, `VERSION`, `EXAMPLE`, ...):
`NAME EXAMPLE` fails with "uda_plugin requires NAME, LIBNAME, ENTRY_FUNC and SOURCES." because
`EXAMPLE` is read as the next keyword.
{: .warning }

## Build, install, register

`UDA_PREFIX` is the prefix UDA is installed in (it holds `lib/cmake/UDA` and `lib/pkgconfig`). In the `LEGACY` layout the library directory is `lib`; other layouts use `CMAKE_INSTALL_LIBDIR` (`lib64`, or a multiarch directory such as `lib/x86_64-linux-gnu`).

```sh
export UDA_PREFIX=/opt/uda
cmake -S . -B build -DCMAKE_PREFIX_PATH=$UDA_PREFIX -DCMAKE_INSTALL_PREFIX=$UDA_PREFIX
cmake --build build
cmake --install build --component plugins     # library + udaPlugins_DEMO.conf
cat $UDA_PREFIX/etc/plugins/udaPlugins_DEMO.conf >> $UDA_PREFIX/etc/plugins/udaPlugins.conf
```

The registration line `uda_plugin()` wrote (see [Registering a plugin]({{ '/plugins/registration/' | relative_url }}) for the fields):

```
DEMO, function, demoPlugin, libdemo_plugin.dylib, *, 2, 1, 1, Demo out-of-tree UDA plugin, DEMO::add(a=1,b=2)
```

On Linux the library is `libdemo_plugin.so` and so is the name in the line. Append the line as shown, or let `install_plugin` do it:

```sh
$UDA_PREFIX/bin/install_plugin install DEMO     # adds the line from udaPlugins_DEMO.conf; nothing else changes
```

See [Registering a plugin]({{ '/plugins/registration/' | relative_url }}#install_plugin).

`uda_plugin()` already marked the library as a plugin (it carries the
[ABI stamp]({{ '/creating_plugins/' | relative_url }}#interface-versions-and-the-abi-stamp)), so a server of the same release loads it.
The shipped `udaserver.cfg` puts the plugin directory on the library path.

Re-running UDA's own `cmake --install` overwrites `udaPlugins.conf`, so the appended line is lost; repeating
the append adds the line twice.

Next: [Run a server and call the plugin]({{ '/plugins/run-and-call/' | relative_url }}).
