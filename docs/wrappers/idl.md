---
layout: default
title: IDL
nav_order: 3
parent: Wrappers
---

# IDL
{:.no_toc}

The IDL wrapper is a loadable module (DLM, `uda.so` or `uda.dll`) over the UDA client library, with a set of
`.pro` routines on top. **Not tested for 2.10: no IDL licence was available; this page is written from the wrapper's source.** It needs a commercial IDL installation. Everything below is taken from the wrapper's source in `source/wrappers/idl`. No CI job builds the wrapper (the workflows either
set `-DNO_IDL_WRAPPER=ON` or do not mention it), and the `.pro` files are largely unchanged legacy code that
predates the current client (their headers are dated 2000 to 2013).

## Contents
{:.no_toc}
1. TOC
{:toc}

## Get it

It is built with UDA when CMake finds an IDL SDK (`find_package( IDL )` in `source/wrappers/CMakeLists.txt`) and
`NO_IDL_WRAPPER` is not set; without the SDK it is skipped with a warning. To build it against an already installed client,
see [Build the wrappers separately: IDL wrapper]({{ '/client_installation/build-wrappers/' | relative_url }}).
`-DFAT_IDL=ON` builds a variant with the server linked in.

The build installs the DLM and its `uda.dlm` description file to `<prefix>/dlm` (`lib/uda/idl` with the GNU
layout) and the `.pro` routines to `<prefix>/idl` (`share/uda/idl`): `getdata.pro`, `getstruct.pro`, `getfile.pro`,
`gettext.pro`, `getgeomdata.pro`, `calluda.pro` (`source/wrappers/idl/CMakeLists.txt`, `cmake/UDAInstallDirs.cmake`).
How IDL finds a DLM and the routines is IDL's own configuration and is not covered here.

## Get a signal

The server comes from `UDA_HOST` and `UDA_PORT` in the environment (see
[Connecting]({{ '/client_usage/connecting/' | relative_url }})). `GETDATA` is the high-level routine:

```idl
trace = getdata('amb_ccbv03', 14504)               ; signal name and a pulse number, or a source string
trace = getdata('amb_ccbv03', 'MAST::14504')
```

From the header of `getdata.pro`: it returns a structure, or `{erc: -1, errmsg: ...}` after an error (check `trace.erc`).
On success the structure has `name`, `source`, `status`, `data`, `dunits`, `dlabel`, `eclass`, `edata` (the errors, if
`eclass` is 1), `erc`, `errmsg`, and for each dimension a sub-structure: `time`/`tunits`/`tlabel` for the time
dimension and `x`, `y`, `z`, `w`, `v`, `u` (with `...units` and `...label`) for the others, up to 7 dimensions. The
keywords are `/tfirst` and `/tlast` (put the time axis first or last), `/allowbad`, `/noecho`, `handle=` and `pass=`.
The examples in its header use MAST signal names, which only exist on a MAST server; ask your server's
administrators for signal names.

| Routine | Use |
|:--------|:----|
| `getdata(name, source)` | numeric or string data with dimensions and errors, as above |
| `getstruct(signal, source)` | hierarchical (structured) data; `getdata` calls it itself for a structured result |
| `gettext(path)` | a text file from the server through the BYTES plugin; returns `{erc, errmsg, text}` |
| `getfile(path, outputfile)` | downloads a file from the server through the BYTES plugin |
| `callidam2(name, source, ...)` | the low-level call that returns a handle structure, used by the routines above |

The DLM functions are listed in `uda.dlm`: `idamgetapi`, `idamputapi`, `callidam`, `callidam2`, `getidamdata`,
`getidamdimdata`, `freeidam`, `freeidamall`, `geterrorcode`, `geterrormsg`, `getrank`, `getdatanum`, `getdatatype`,
`getdatalabel`, `getdataunits`, `getdimnum` and more, mirroring the C accessors of
[The C API]({{ '/client_usage/c-api/' | relative_url }}).

## Limits

- Cancelling requests is not wired up for IDL ([Cancelling requests]({{ '/client_usage/cancelling/' | relative_url }})).
- `getgeomdata.pro` is a stub that returns the error `MAST-U GEOMETRY PLUGIN IS NOT INSTALLED`.
- `getdata` stops at 7 dimensions (`Too many dimensions for GETDATA`).
