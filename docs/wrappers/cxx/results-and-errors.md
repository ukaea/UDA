---
layout: default
title: Results, errors and options
nav_order: 2
parent: C++
grand_parent: Wrappers
---

# C++: results, errors and options

## What a result holds

`client.get(signal, source)` returns a `const uda::Result&` that the client owns and frees when the
client is destroyed. It has the metadata, and `data()` gives the values:

| `Result` member | Meaning |
|:----------------|:--------|
| `rank()`, `size()`, `shape()` | number of dimensions, number of elements, size of each dimension |
| `label()`, `units()`, `description()` | strings; empty if the server sent none |
| `data()` | the values, as a `uda::Data*` (below) |
| `hasErrors()`, `errors()` | the error values, if the server sent any, as a `Data*` (`nullptr` if not) |
| `dim(n, uda::Result::DATA)`, `timeDim(...)`, `hasTimeDim()` | dimension `n`, counted as UDA counts them: dimension 0 varies fastest in the data |
| `isTree()`, `tree()` | structured data (below) |
| `meta()` | database records, when the `PROP_META` option is set |
| `errorCode()`, `errorMessage()` | the status of the request |

The dynamic type of `data()` follows the rank and type of the result (`source/wrappers/c++/result.cpp`):

| Result | `Data` subclass | Read with |
|:-------|:----------------|:----------|
| rank 0, one element | `uda::Scalar` | `as<T>()` |
| rank 0, several elements | `uda::Vector` | `as<T>()` returns a `std::vector<T>`; `at<T>(i)` |
| rank 1 or more | `uda::Array` | `as<T>()` returns a `std::vector<T>`; `shape()`, `dims()` |
| string, rank 0 or 1 | `uda::String` | `str()` |
| string, rank 2 or more | `uda::Array` of `std::string` | `as<std::string>()` |
| other types | the shared null `Array` | `isNull()` is true |

`T` must be exactly the type the data is stored as (`type()` returns its `std::type_info`), or the
call throws `boost::bad_any_cast`. The mapping is the UDA type to its C type: for example a double
signal is `double`, and a UDA INT is `int`. `Dim::as<T>()` has the same rule.

The `Array` and `Dim` objects refer to memory the client owns: do not use them after the client is
destroyed or `Client::close()` is called.

## Errors

```cpp
try {
    client.get("testplugin::errortest(test=1)", "");
} catch (const uda::ServerException& ex) {
    std::cout << ex.what() << "\n";    // [testplugin]: Test #1 of Error State Management
}
```

| Exception | Thrown when |
|:----------|:------------|
| `uda::ServerException` | the request failed (an error reported by the server or a plugin) |
| `uda::ProtocolException` | the error code is a protocol error (1 to 24, or 61 to 65) |
| `uda::CancelledException` | the request was aborted: see [Cancelling requests]({{ '/wrappers/cxx/cancelling/' | relative_url }}) |
| `uda::InvalidUseException` | the wrapper was misused, for example a bool option set with an integer |
| `uda::BatchServerException`, `uda::BatchProtocolException` | thrown instead of `ServerException` and `ProtocolException` by `get_batch(..., BatchErrorPolicy::Raise)` for the first failed request. They derive from those classes (so existing `catch` blocks still match) and from `uda::BatchErrorInfo`, whose `error()` gives the request's index, code and message |

They all derive from `uda::UDAException`, which derives from `std::exception`; `backtrace()` gives
the server's error stack.

## Several signals at once

```cpp
// Results in request order, with a per-request error instead of an exception
auto items = client.get_batch({"testplugin::scalartest()", "nosuch::x()"}, "",
                              uda::BatchErrorPolicy::Collect);
for (const auto& item : items) {
    if (item.error) {
        std::cout << "request " << item.error->index << " failed: " << item.error->message << "\n";
    } else {
        std::cout << "ok, rank " << item.result->rank() << "\n";
    }
}
```

Running this prints `ok, rank 0` and `request 1 failed: Error locating data plugin`. The collecting form
needs protocol version 11 on the client and the server; see [Batch requests]({{ '/client_usage/batch/' | relative_url }}).

`client.get_batch(signals, source)` without a policy returns a `uda::ResultList`: it either returns every result or
throws. Look the results up with `list.at(handle)` for each of `list.handles()`; `handles()` is not in request
order, so use the collecting form when the order matters.

## Options

```cpp
uda::Client::setProperty(uda::PROP_TIMEOUT, 30);      // options with a value take an int
uda::Client::setProperty(uda::PROP_DATADBLE, true);   // flags take a bool
int timeout = uda::Client::property(uda::PROP_TIMEOUT);   // 30
```

`property()` returns the stored flag bits, not 0 or 1, for some flags: `PROP_DB_ONLY` gives 256, `PROP_IDLE_TIMEOUT` 512 and
`PROP_ALTDATA` 1 when set. Test them for non-zero.

See [Client options]({{ '/client_usage/options/' | relative_url }}) for what each option does. Setting a
flag with an integer, or a value option with a bool, throws `InvalidUseException`.

## Structured data

```cpp
const uda::Result& result = client.get("testplugin::test4()", "");
if (result.isTree()) {
    uda::TreeNode root = result.tree();
    uda::TreeNode node = root.child(0);
    for (const std::string& name : node.atomicNames()) {
        std::cout << name << "\n";                  // value
    }
}
```

`TreeNode` also has `findStructureDefinition`, `findStructureComponent`, `atomicScalar`, `atomicVector`,
`atomicArray`, `structData` and `data()` (a `void*` to the structure, to cast to a matching `struct`):
see `source/wrappers/c++/treenode.hpp`. These are not demonstrated here.

## Sending data

`Client::put(instruction, data)` has overloads for scalars, `std::vector`s and `uda::Array` of the
numeric types, and `put(instruction)` sends an instruction alone. They return the status of the
request. A put only works against a plugin that implements it, and is not demonstrated here.
