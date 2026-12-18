---
layout: default
title: Client options
nav_order: 4
parent: Using the UDA client
---

# Client options
{:.no_toc}

Options change what the server sends or how the client hands data back. Each option is held per
client thread (except `VERBOSE` and `DEBUG`, which set the process-wide log level) and is sent to the server with every request, so a change takes effect from the next
request onwards.

## Contents
{:.no_toc}
1. TOC
{:toc}

## Setting options from each API

The same options are available from every API, under slightly different names (see the table below).

```py
# python
client.set_property(pyuda.Properties.GET_DATA_DOUBLE, True)    # switch a flag on
client.set_property(pyuda.Properties.GET_DATA_DOUBLE, False)   # back to the default
client.set_property(pyuda.Properties.TIMEOUT, 30)              # options that take a value
client.get_property(pyuda.Properties.GET_DATA_DOUBLE)
```

```cpp
// C++
uda::Client client;
client.setProperty(uda::PROP_DATADBLE, true);
client.setProperty(uda::PROP_TIMEOUT, 30);
int value = client.property(uda::PROP_DATADBLE);
```

```c
/* C: property names are case-insensitive */
udaSetProperty("get_datadble");
udaSetProperty("timeout=30");
int value = udaGetProperty("get_datadble");
udaResetProperty("get_datadble");   /* one option back to its default */
udaResetProperties();               /* every option back to its default */
```

## Available options

All flags default to off. "Server" in the last column means the option changes what the server sends; "Client" means it changes how the client library hands data back to you; "Plugin" means it is passed to the data-access plugin, and only plugins that support it act on it.

| Python (`pyuda.Properties.`) | C++ (`uda::`) | C (`udaSetProperty`) | Default | Effect | Applied by |
|:--|:--|:--|:--|:--|:--|
| `GET_DATA_DOUBLE` | `PROP_DATADBLE` | `get_datadble` | off | A request to the data plugin to return the data in double precision. The server core does not apply it and none of the plugins shipped with UDA act on it (the UDA forwarding plugin passes it to the remote server), so whether it has an effect depends on your site's data plugin. See the note below. | Plugin |
| `GET_DIM_DOUBLE` | `PROP_DIMDBLE` | `get_dimdble` | off | Return dimension (coordinate) data as double precision. Only dimensions that the server holds in compressed form are converted. With `GET_TIME_DOUBLE` also set, only the time dimension is considered. | Server |
| `GET_TIME_DOUBLE` | `PROP_TIMEDBLE` | `get_timedble` | off | Return the time dimension as double precision, if the server holds it in compressed form. | Server |
| `GET_NO_DIM_DATA` | `PROP_NODIMDATA` | `get_nodimdata` | off | A request to the data plugin not to return coordinate (dimension) data. The server core does not apply it and none of the plugins shipped with UDA act on it (the UDA forwarding plugin passes it to the remote server), so whether it has an effect depends on your site's data plugin. | Plugin |
| `NO_DIM_COMPRESSION` | `PROP_NO_DIM_COMPRESSION` | `noDimCompression` | off | Always send dimension data as full arrays. See [Dimension compression](#dimension-compression). | Server |
| `GET_SCALAR` | `PROP_SCALAR` | `get_scalar` | off | Reduce rank-1 data to a scalar when its dimension values are all zero. | Server |
| `GET_AS_IS` | `PROP_ASIS` | `get_asis` | off | Return data as stored in the archive, without the corrections described in the metadata catalogue. | Server |
| `GET_UNCALIBRATED` | `PROP_UNCAL` | `get_uncal` | off | Skip the calibration correction. | Server |
| `GET_NOT_OFFSET` | `PROP_NOTOFF` | `get_notoff` | off | Skip the timing offset correction. | Server |
| `META` | `PROP_META` | `get_meta` | off | Also return the database records used to locate and correct the data. | Server |
| `GET_BYTES` | `PROP_BYTES` | `get_bytes` | off | Return raw ADC values, without applying calibration. | Plugin |
| `ALT_DATA` | `PROP_ALTDATA` | `altData` | off | Use alternative (legacy) signal names, such as the efit++ legacy efm names. | Server |
| `ALT_RANK` | `PROP_ALTRANK` | `altRank=<n>` | 0 | Intended to choose which alternative source to use with `ALT_DATA`. It cannot reach the server in 2.10: see the note below. | None |
| `DB_ONLY` | `PROP_DB_ONLY` | `dbOnly` | off | Fail requests for signals not in the metadata database, with no fall-back to a file lookup. | Plugin |
| `GET_BAD` | `PROP_BAD` | `get_bad` | off | Return data even when its status marks it as bad. By default such a request fails with code -17000 (`DATA_STATUS_BAD`), "Data Status is BAD ... Data are Not Usable!". | Client |
| `GET_SYNTHETIC` | `PROP_SYNTHETIC` | `get_synthetic` | off | Return synthetic data generated from the data's error model, where one is defined. | Client |
| `TIMEOUT` | `PROP_TIMEOUT` | `timeout=<seconds>` | 600, or `UDA_TIMEOUT` | How long the server stays alive. See [Timeout](#timeout). | Server |
| `IDLE_TIMEOUT` | `PROP_IDLE_TIMEOUT` | `idleTimeout` | off | Count the timeout as idle time between requests rather than total lifetime. | Client |
| `VERBOSE` | `PROP_VERBOSE` | `verbose` | off | Client log level INFO. | Client |
| `DEBUG` | `PROP_DEBUG` | `debug` | off | Client log level DEBUG. | Client |
| `FILE_CACHE` | — | `fileCache` | off | In 2.10 the client file cache is write-only: entries are written but never read back. Leave `FILE_CACHE` unset. Not used while `UDA_AUTH_TOKEN` is set (see [Authentication]({{ '/authentication/#client-caches' | relative_url }})). | Client |
| `REUSE_LAST_HANDLE` | — | `reuseLastHandle` | off | Reuse the last data handle for the next request. The application must already have freed it. | Client |
| `FREE_AND_REUSE_LAST_HANDLE` | — | `freeAndReuseLastHandle` | off | Free the data held by the last handle and reuse that handle for the next request. | Client |


Notes:
- `udaGetProperty` (C) and `Client::property` (C++) return the flag's bit value for some flags, not 1: 256 for `dbOnly`, 512 for `idleTimeout`, 1 for `altData`. Test for non-zero.
- Resetting `VERBOSE` or `DEBUG` turns client logging off entirely, whichever of the two was set.
- `TIMEOUT` and `ALT_RANK` take a number: in Python pass it as the value, for example `client.set_property(pyuda.Properties.ALT_RANK, 2)`. All other options are on/off flags.
- Options marked "None" are accepted and stored but nothing reads them. Options marked "Plugin" do nothing unless the plugin serving the request supports them.

### Notes on specific options

- `GET_DATA_DOUBLE` is only a request to the data plugin, and the plugins shipped with UDA do not act on it, so the
  result may keep its stored type. The portable route is to convert in your own code: `getIdamDoubleData()` in C,
  `astype(float)` on a NumPy array in Python.
- `ALT_RANK` (and `UDA_ALTRANK`) have no effect in 2.10: the value is reset before every request and never reaches the server.
- `GET_NO_DIM_DATA` is likewise only a request to the data plugin, and the plugins shipped with UDA do not act on it, so dimension data may still be returned.

## Timeout

A server process is started for each client connection and stays alive for 600 seconds by default
(`UDA_TIMEOUT` in the environment changes the default), measured from its start; once that has passed the server
exits and the next request starts a new one. `IDLE_TIMEOUT` changes what is timed: with it set the time counted is
the time since the last request, so a busy client keeps its server.

```py
client.get_property(pyuda.Properties.IDLE_TIMEOUT)               # False: total lifetime (the default)
client.set_property(pyuda.Properties.IDLE_TIMEOUT, True)         # time between requests instead
client.set_property(pyuda.Properties.TIMEOUT, 30)                # 30 seconds instead of 600
```

```c
udaSetProperty("timeout=30");
udaSetProperty("idleTimeout");
```

## Dimension compression

`NO_DIM_COMPRESSION` is described on its own page: [Dimension compression]({{ '/client_usage/dimension-compression/' | relative_url }}).
