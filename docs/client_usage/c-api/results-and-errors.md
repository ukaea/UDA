---
layout: default
title: Results, errors and threads
nav_order: 1
parent: The C API
grand_parent: Using the UDA client
---

# C API: results, errors and threads

## The pattern

1. `int handle = idamGetAPI(signal, source)` sends the request and blocks until the reply. The
   `signal` and `source` strings are interpreted by the server's plugins:
   `plugin::function(arg=value)` calls a plugin function, and `help::help()` is a request that
   every default server answers.
2. A **negative** handle is an error code (negated); a valid handle can also carry an error.
   `getIdamErrorCode(handle)` and `getIdamErrorMsg(handle)` give the code and message (for a
   negative handle, those of the client's error stack).
3. Read the result through the accessors below, using the handle.
4. `udaFree(handle)` frees the result's memory; `udaFreeAll()` frees everything. Pointers returned by
   `getIdamData` and the other pointer accessors belong to the client and are invalid after that. Some
   become invalid sooner: see [How long pointers stay valid](#how-long-pointers-stay-valid).

```c
int handle = idamGetAPI("nosuch::x()", "");
/* handle = -999, getIdamErrorCode(handle) = 999, getIdamErrorMsg(handle) = "Error locating data plugin" */

handle = idamGetAPI("testplugin::errortest(test=1)", "");
/* handle = -9991, code 9991, message "Test #1 of Error State Management" */
```

Client-side error codes are negative: see the list at the top of `client/udaClient.h`
(`NO_SOCKET_CONNECTION` -10000, `UDA_REQUEST_CANCELLED` -19000, `DATA_STATUS_BAD` -17000, ...).

## Reading a result

All take the `handle`. Declared in `client/accAPI.h`.

| Function | Returns |
|:---------|:--------|
| `getIdamRank(h)`, `getIdamDataNum(h)` | number of dimensions, total number of elements |
| `getIdamDataType(h)` | a type code (below) |
| `getIdamData(h)` | `char*` to the data in its stored type: cast it according to `getIdamDataType` |
| `getIdamDoubleData(h, double* out)`, `getIdamFloatData(h, float* out)` | copy the data, converted, into your buffer (`getIdamDataNum(h)` elements; twice that for complex data) |
| `getIdamDataLabel(h)`, `getIdamDataUnits(h)`, `getIdamDataDesc(h)` | label, units and description strings |
| `getIdamErrorType(h)`, `getIdamError(h)` | type and values of the error array; the type is `UDA_TYPE_UNKNOWN` (0) if the server sent none |
| `getIdamDimNum(h, n)`, `getIdamDimType(h, n)` | length and type code of dimension `n` |
| `getIdamDimData(h, n)`, `getIdamDoubleDimData(h, n, out)` | the coordinate values of dimension `n`, raw or converted |
| `getIdamDimLabel(h, n)`, `getIdamDimUnits(h, n)` | its label and units |
| `getIdamOrder(h)` | the index of the time dimension, or -1 if there is none |
| `getIdamDataStatus(h)` | the data's quality status |
| `getIdamServerHost()`, `getIdamServerPort()` | the server in use |

Dimensions are numbered as UDA numbers them: dimension 0 varies fastest in the data array. In the
Python wrapper they are listed in the reverse order, so that they match the axes of the NumPy array.

String results (type `UDA_TYPE_STRING`, 17) are read with `getIdamData`:

```c
int h = idamGetAPI("help::version()", "");
printf("%s\n", getIdamData(h));       /* the server's UDA version */
udaFree(h);
```

The type codes are in `clientserver/udaTypes.h`: `UDA_TYPE_CHAR` 1, `SHORT` 2, `INT` 3, `UNSIGNED_INT` 4,
`LONG` 5, `FLOAT` 6, `DOUBLE` 7, `UNSIGNED_CHAR` 8, `UNSIGNED_SHORT` 9, `UNSIGNED_LONG` 10, `LONG64` 11,
`UNSIGNED_LONG64` 12, `COMPLEX` 13, `DCOMPLEX` 14, `STRING` 17, `COMPOUND` 18 and others.

## How long pointers stay valid

- **A later request can invalidate** the pointers returned by `getIdamErrorMsg`, `getIdamDataLabel`, `getIdamDataUnits`,
  `getIdamDataDesc`, `getIdamDataBlock` and `getIdamProperties`, even if you have not freed the handle. They point into the
  client's table of results, which moves when it grows. Copy the string or value before the next request, or call the
  accessor again after it.
- The arrays returned by `getIdamData` and `getIdamDimData`, and the dimension labels and units, stay where they are until
  you free the handle. The exception is a client set to reuse its last handle (`reuseLastHandle` or `freeAndReuseLastHandle`),
  where the next request replaces the result.
- **None of this is safe across threads.** The accessors take no lock, so a request in one thread can move the table while
  another thread is reading a result. Do not call an accessor, or use a pointer from the first list, while another
  thread may be making a request or freeing results. Use your own lock around both, and copy what you need while you
  hold it.

## Several requests

`idamGetBatchAPI` sends several requests in one round trip: see [Batch requests]({{ '/client_usage/batch/' | relative_url }}).

## Options and threads

[Client options]({{ '/client_usage/options/' | relative_url }}) are set with `udaSetProperty("name")` and
`udaSetProperty("name=value")`. They are held per thread, so a new thread starts with the defaults. The exceptions are `verbose` and `debug`, which set the
process-wide log level. A request holds a process-wide lock while it runs. Apart from `udaCancelAPI()`, do not call the library from one
thread while another thread's request is in progress: see [Cancelling requests]({{ '/client_usage/cancelling/' | relative_url }}).

## Sending data

`idamPutAPI(instruction, PUTDATA_BLOCK*)` sends an instruction and, optionally, a block of data
(`client/udaPutAPI.h`; the block is declared in `clientserver/udaStructs.h`: type, rank, count, shape and a
pointer to the data). What happens to it is up to the plugin the instruction names, so a put only
works against a plugin that implements it. The C++ wrapper has `Client::put` overloads for scalars and
vectors. A put is not atomic on the server, so it is never cancelled (see
[Cancelling requests]({{ '/client_usage/cancelling/' | relative_url }})). No put example is given here: the plugins shipped with UDA do not accept a put block.
