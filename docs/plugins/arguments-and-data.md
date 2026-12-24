---
layout: default
title: Arguments and returning data
parent: Creating a UDA plugin
nav_order: 3
---

# Arguments and returning data

```cpp
const char* function = plugin_interface->request_data->function;                 // "add"
const NAMEVALUELIST* args = &plugin_interface->request_data->nameValueList;      // a=2,b=40

int a = 0;
if (!findIntValue(args, &a, "a")) { /* not supplied */ }

return setReturnDataIntScalar(plugin_interface->data_block, a, "the value of a");
```

The plugin returns `0` for success. Any other value is an error: record it first, see
[Errors, logging and calling other plugins]({{ '/plugins/errors-and-logging/' | relative_url }}).

## What the request holds

`plugin_interface->request_data` is a `REQUEST_DATA` (`clientserver/udaStructs.h`, relative to the installed `include/uda`).
For `PLUGIN::function(a=1,b=2)` the plugin reads:

| Field | Holds |
|---|---|
| `function` | the function name, `function` above |
| `nameValueList` | the `name=value` arguments (`pairCount`, `nameValue[i].name`, `.value`) |
| `signal`, `source` | the signal and source strings of the client's request |
| `subset` | the subset instructions, e.g. `[0:10]` |
| `exp_number`, `pass`, `path`, `file`, `format`, `archive`, `device_name` | the other parsed parts of the request |

Other interface fields a plugin uses: `data_block` (the result), `environment`, `client_block`,
`error_stack`, `userdefinedtypelist`, and `pluginList` (for calling other plugins).

## Finding arguments

All lookups take the list as a `const NAMEVALUELIST*` and return `false` if the argument is absent.
Names are matched without regard to case, and a name may list alternatives separated by `|`
(`"n|count"`). `findValue(args, "flag")` only tests that the argument is present.

| Function | Stores into |
|---|---|
| `findIntValue`, `findLongIntValue`, `findUnsignedLongValue`, `findShortValue`, `findCharValue`, `findFloatValue` | the matching C type (a negative value is "not supplied" for `findUnsignedLongValue`) |
| `findStringValue(args, const char** value, name)` | a pointer into the request: copy it if it must outlive the call |
| `findIntArray`, `findFloatArray`, `findDoubleArray(args, T** values, size_t* n, name)` | an array and its length |

To require an argument and return an error if it is missing:

```cpp
NAMEVALUELIST* list = &plugin_interface->request_data->nameValueList;

const char* path = nullptr;
UDA_PLUGIN_FIND_REQUIRED_VALUE(plugin_interface, *list, path, String);   // looks for path=...

double* values = nullptr;
size_t nvalues = 0;                                                      // the macro fills n<variable>
UDA_PLUGIN_FIND_REQUIRED_ARRAY(plugin_interface, *list, values, Double); // looks for values=...
```

`TYPE` is `String`, `Int`, `LongInt`, `UnsignedLong`, `Short`, `Char` or `Float` for values, and `Int`, `Float`
or `Double` for arrays. A missing argument raises error 999 with
`Required argument '<name>' not given`. To give your own code and message, test the lookup yourself as the
[first plugin]({{ '/plugins/quickstart/' | relative_url }}) does.

## Returning data

Each call replaces `plugin_interface->data_block`. The helpers allocate it and copy your values
(`memcpy`, or `strdup` for strings), so the plugin keeps ownership of its own buffers and may free them on return.
The last argument is a description (`nullptr` for none).

| Result | Call |
|---|---|
| scalar | `setReturnDataIntScalar(db, v, desc)`; also `Char`, `Short`, `Long`, `Float`, `Double` and the `Unsigned` variants |
| string | `setReturnDataString(db, "text", desc)` |
| array | `setReturnDataDoubleArray(db, values, rank, shape, desc)`: `shape` is a `size_t[rank]`; also `Float`, `Int`, `Long`, `Unsigned...` and `UnsignedChar` |
| anything else | `setReturnData(db, void* value, size_t bytes, UDA_TYPE type, int rank, const int* shape, desc)` |

For `setReturnData`, `bytes` must cover the whole shape: the product of all its extents times the size of one element.
A rank of 0 means one element, except for a `UDA_TYPE_STRING`, which is one string of `bytes` characters. Give an array
its rank and shape, also when it is a block of bytes: `UDA_TYPE_CAPNP` and `UDA_TYPE_OPAQUE` data have a rank of 1 and
the number of bytes as the shape. From 2.10.1 a call that does not follow this returns an error.

Every dimension these helpers create is an index axis (0, 1, 2, ...) of type unsigned int. A scalar has
rank 0. To return real dimension values, fill `data_block->dims` yourself after the call (`DIMS` in `udaStructs.h`; `source/plugins/viewport/viewport.cpp`
sets `dims[0].dim` to an explicit array).

**64-bit integer dimensions.** If you supply a dimension as a model (`compressed = 1`) rather than an array, its values are
calculated in double precision, which holds every integer only up to 2^53 (about 9.0e15). For `UDA_TYPE_LONG64` and
`UDA_TYPE_UNSIGNED_LONG64`, and `UDA_TYPE_LONG` and `UDA_TYPE_UNSIGNED_LONG` where `long` is 64 bits, a model of integers is
exact if the start, the step, every value and (for method 0) every `i*step` lie within ±2^53. Beyond that each is rounded to
the nearest integer a double can hold: a multiple of 2 up to 2^54, of 4 up to 2^55, and so on. Neighbouring values can
become equal, and no error is reported. Nanoseconds since 1970 (about 1.8e18) are rounded to multiples of 256, for example.
Method 2, which lists the values, is exact. For large values, set `dim` to an array and leave `compressed` at 0: the server
compresses an array only when the client will rebuild it exactly.

## Data put by the client

The data of a put are in `plugin_interface->request_data->putDataBlockList`: `blockCount` blocks, each a `PUTDATA_BLOCK`
with its `data_type`, `rank`, `shape`, `count` and `data`.

An array of strings from pyuda is one block of type `UDA_TYPE_STRING` and rank 2, with the number of strings and the length
of the longest one as its `shape`. Each string takes a row of `shape[1] + 1` characters, padded with null characters: the
shape does not count the terminator, but `count` does. String `i` therefore starts at `data + i * (shape[1] + 1)`.

## Verified claims (interface version 2)

With OIDC authentication enabled, `plugin_interface->auth_payload` carries the verified token claims. Read them with
`authPayloadValue(key, pi)`, `authPayloadPath("realm_access.roles[0]", pi)`, `authPayloadJSONString(pi)` and
`authPayloadContains("scope", "read", pi)`; each returns `nullptr` or `false` when there are none. The path syntax
is in [Authentication]({{ '/authentication/' | relative_url }}).
