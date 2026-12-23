---
layout: default
title: C++
nav_order: 2
parent: Wrappers
has_children: true
---

# C++ wrapper
{:.no_toc}

`uda::Client` is a C++17 wrapper over the C client API. Results are typed objects, errors are exceptions.

## Contents
{:.no_toc}
1. TOC
{:toc}

## Get it

The wrapper is built with UDA unless you configure with `-DNO_CXX_WRAPPER=ON`. It needs the Boost
headers (`source/wrappers/CMakeLists.txt`). The UDA build installs the headers under
`<prefix>/include/uda/c++`, the library `libuda_cpp`, and the pkg-config module `uda-cpp`. To build only the
wrapper against an installed client, see
[Build the wrappers separately: C++ wrapper]({{ '/client_installation/build-wrappers/' | relative_url }}).

## Get a signal

```cpp
#include <UDA.hpp>

#include <iostream>
#include <memory>

int main(int argc, char** argv)
{
    // Server from the command line, otherwise from UDA_HOST and UDA_PORT
    if (argc == 3) {
        uda::Client::setServerHostName(argv[1]);
        uda::Client::setServerPort(std::stoi(argv[2]));
    }

    try {
        uda::Client client;
        const uda::Result& result = client.get("help::version()", "");

        // data() returns a new wrapper object that the caller owns, except that a type the wrapper
        // cannot convert gives a shared null object, which must not be deleted
        uda::Data* raw = result.data();
        if (raw->isNull()) {
            std::cerr << "unsupported data type\n";
            return 1;
        }
        std::unique_ptr<uda::Data> data(raw);
        if (auto* text = dynamic_cast<uda::String*>(data.get())) {
            std::cout << "server version: " << text->str() << "\n";
        }
    } catch (const uda::UDAException& ex) {
        std::cerr << "UDA error: " << ex.what() << "\n";
        return 1;
    }
    return 0;
}
```

Build and run it. The pkg-config module `uda-cpp` supplies the include and library paths, except that Boost
headers must already be on the compiler's include path (for example `-I/opt/homebrew/include` for a Homebrew Boost on macOS):

```sh
export PKG_CONFIG_PATH=<prefix>/lib/pkgconfig:$PKG_CONFIG_PATH      # only if UDA is not in a system prefix
c++ -std=c++17 hello.cpp -o hello $(pkg-config --cflags --libs uda-cpp)
export LD_LIBRARY_PATH=<prefix>/lib:$LD_LIBRARY_PATH                # DYLD_LIBRARY_PATH on macOS
./hello uda.example.org 56565
```

The library directory is `<prefix>/lib` in most layouts; some use `lib64` or a multiarch directory such as `lib/x86_64-linux-gnu`. See [Consuming UDA]({{ '/client_installation/consume/' | relative_url }}).

```
server version: 2.10.0
```

A prefix that is not a system location needs the library path set to run the program. On Linux the pkg-config
files list `libtirpc` in `Requires` when UDA was built with it. For installing UDA
see [Client installation]({{ '/client_installation/' | relative_url }}).
`help::version()` is answered by the HELP plugin, which every default server registers.

`setServerHostName` and `setServerPort` are static: they apply to the whole process, and to clients
created later. Without them the client reads `UDA_HOST` and `UDA_PORT` (see
[Connecting]({{ '/client_usage/connecting/' | relative_url }})).

## Numeric data

This program reads a numeric signal with its dimension. It uses the TESTPLUGIN test plugin, which a default server
does not register (the request would fail with `Error locating data plugin`). An administrator enables it by pointing
`UDA_PLUGIN_CONFIG` at `udaPlugins.test.conf`, or with `install_plugin install TESTPLUGIN` (see
[Server installation: packages]({{ '/server_installation/packages/' | relative_url }})).

```cpp
#include <UDA.hpp>

#include <iostream>
#include <memory>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
    // Server from the command line, otherwise from UDA_HOST and UDA_PORT
    if (argc == 3) {
        uda::Client::setServerHostName(argv[1]);
        uda::Client::setServerPort(std::stoi(argv[2]));
    }

    try {
        uda::Client client;
        const uda::Result& result = client.get("testplugin::array1dtest()", "");

        std::cout << "rank " << result.rank() << ", size " << result.size() << "\n";
        std::cout << "label '" << result.label() << "', units '" << result.units() << "'\n";

        // data() returns a new wrapper object on every call, which the caller owns,
        // except that a type the wrapper cannot convert gives a shared null object
        uda::Data* raw = result.data();
        if (raw->isNull()) {
            std::cerr << "unsupported data type\n";
            return 1;
        }
        std::unique_ptr<uda::Data> data(raw);

        if (auto* array = dynamic_cast<uda::Array*>(data.get())) {
            std::vector<double> values = array->as<double>();
            std::cout << "values[0..2] = " << values[0] << " " << values[1] << " " << values[2] << "\n";
        }

        uda::Dim dim = result.dim(0, uda::Result::DATA);
        std::vector<int> axis = dim.as<int>();
        std::cout << "dim 0: " << dim.size() << " points, axis[99] = " << axis[99] << "\n";
    } catch (const uda::UDAException& ex) {
        std::cerr << "UDA error: " << ex.what() << "\n";
        return 1;
    }
    return 0;
}
```

Build and run it the same way (`get_signal.cpp`). Output:

```
rank 1, size 100
label '', units ''
values[0..2] = 0 1 2
dim 0: 100 points, axis[99] = 99
```

## More

- [Results, errors and options]({{ '/wrappers/cxx/results-and-errors/' | relative_url }}): what a result holds, exceptions, several signals at once, options, structured data, sending data.
- [Cancelling requests]({{ '/wrappers/cxx/cancelling/' | relative_url }}).
- The C API underneath: [Using the UDA client]({{ '/client_usage/' | relative_url }}).

## Where each old section went

These sections moved; the old links still land on this page.

| Old section | Now |
|:--|:--|
| <a id="cancelling-requests"></a>Cancelling requests | [Cancelling requests]({{ '/wrappers/cxx/cancelling/' | relative_url }}) |
