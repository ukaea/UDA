---
layout: default
title: Using the UDA client
nav_order: 5
---

# Using the UDA client 
{:.no_toc}

This section will describe the main features to be aware of in the UDA client library.

## Contents
{:.no_toc}
1. TOC 
{:toc}

## Connection details

Two fields define the server that a client will connect to: the server address (as an IP or DNS name) and a port number. These details can either be set as environment variables in the shell before launching your client application, or can be set through API functions (the exact syntax will depend on the wrapper you use). 

syntax using environment variables:
```sh
export UDA_HOST=<server_address>
export UDA_PORT=<port_number>
```

example syntax using the python wrapper:
```py
pyuda.Client.server = "<server_address>"
pyuda.Client.port = <port_number>
```

### Authentication

UDA currently supports authenticaed server access using SSL certificates. The options and certificate locations must be set using environment variables before you connect to an authenticated server. See the Authentication page for more details.

## Configuration flags and settings

There are a number of options that can be set to configure the client properties. Each option is held per client thread and is sent to the server with every request, so a change takes effect from the next request onwards.

### Setting options from each API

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

### Available options

All flags default to off. "Server" in the last column means the option changes what the server sends; "Client" means it changes how the client library hands data back to you; "Plugin" means it is passed to the data-access plugin, and only plugins that support it act on it.

| Python (`pyuda.Properties.`) | C++ (`uda::`) | C (`udaSetProperty`) | Default | Effect | Applied by |
|:--|:--|:--|:--|:--|:--|
| `GET_DATA_DOUBLE` | `PROP_DATADBLE` | `get_datadble` | off | Return data as double precision. | Server |
| `GET_DIM_DOUBLE` | `PROP_DIMDBLE` | `get_dimdble` | off | Return all dimension (coordinate) data as double precision. | Server |
| `GET_TIME_DOUBLE` | `PROP_TIMEDBLE` | `get_timedble` | off | Return the time dimension as double precision. | Server |
| `GET_NO_DIM_DATA` | `PROP_NODIMDATA` | `get_nodimdata` | off | Return the data without its dimension data. | Server |
| `NO_DIM_COMPRESSION` | `PROP_NO_DIM_COMPRESSION` | `noDimCompression` | off | Always send dimension data as full arrays. See [Dimension compression](#dimension-compression). | Server |
| `GET_SCALAR` | `PROP_SCALAR` | `get_scalar` | off | Reduce rank-1 data to a scalar when its dimension values are all zero. | Server |
| `GET_AS_IS` | `PROP_ASIS` | `get_asis` | off | Return data as stored in the archive, without the corrections described in the metadata catalogue. | Server |
| `GET_UNCALIBRATED` | `PROP_UNCAL` | `get_uncal` | off | Skip the calibration correction. | Server |
| `GET_NOT_OFFSET` | `PROP_NOTOFF` | `get_notoff` | off | Skip the timing offset correction. | Server |
| `META` | `PROP_META` | `get_meta` | off | Also return the database records used to locate and correct the data. | Server |
| `GET_BYTES` | `PROP_BYTES` | `get_bytes` | off | Return raw ADC values, without applying calibration. | Plugin |
| `ALT_DATA` | `PROP_ALTDATA` | `altData` | off | Use alternative (legacy) signal names, such as the efit++ legacy efm names. | Server |
| `ALT_RANK` | `PROP_ALTRANK` | `altRank=<n>` | 0 | Choose which alternative source to use with `ALT_DATA`. | Plugin |
| `DB_ONLY` | `PROP_DB_ONLY` | `dbOnly` | off | Fail requests for signals not in the metadata database, with no fall-back to a file lookup. | Plugin |
| `GET_BAD` | `PROP_BAD` | `get_bad` | off | Return data even when its status marks it as bad. By default the data accessors return nothing for bad data. | Client |
| `GET_SYNTHETIC` | `PROP_SYNTHETIC` | `get_synthetic` | off | Return synthetic data generated from the data's error model, where one is defined. | Client |
| `TIMEOUT` | `PROP_TIMEOUT` | `timeout=<seconds>` | 600, or `UDA_TIMEOUT` | How long the server stays alive. See [Timeout](#timeout). | Server |
| `IDLE_TIMEOUT` | `PROP_IDLE_TIMEOUT` | `idleTimeout` | off | Count the timeout as idle time between requests rather than total lifetime. | Server |
| `VERBOSE` | `PROP_VERBOSE` | `verbose` | off | Client log level INFO. | Client |
| `DEBUG` | `PROP_DEBUG` | `debug` | off | Client log level DEBUG. | Client |
| `FILE_CACHE` | — | `fileCache` | off | Read data from, and save data to, local cache files. | Client |
| `REUSE_LAST_HANDLE` | — | `reuseLastHandle` | off | Reuse the last data handle for the next request. The application must already have freed it. | Client |
| `FREE_AND_REUSE_LAST_HANDLE` | — | `freeAndReuseLastHandle` | off | Free the data held by the last handle and reuse that handle for the next request. | Client |

Notes:
- Resetting `VERBOSE` or `DEBUG` turns client logging off entirely, whichever of the two was set.
- `TIMEOUT` and `ALT_RANK` take a number: in Python pass it as the value, for example `client.set_property(pyuda.Properties.ALT_RANK, 2)`. All other options are on/off flags.
- Options marked "Plugin" do nothing unless the plugin serving the request supports them.

### Timeout

When you establish a connection with a UDA server the same connection stays alive for either the duration of the client process (ie multiple data requests are all served by the same server) or when the server timeout duration has passed. 

There are currently 2 modes for how this timeout behavior works and a configuration option exists to toggle between the two. The first (and default) setting is where the timeout time describes the total lifetime of the server. Once this has passed the server process will be killed and a new one will start to server further requests from the client. The second setting is where the timeout time only accumulates between data requests and is reset after each one is fulfilled, so the server is only killed due to inactivity after a specified idle time. 

The value of the timeout duration is also customisable and by default is set to 10 minutes.

example syntax using the python wrapper:
```py

# query the current status of the IDLE_TIMEOUT flag (default is false for total-lifetime behaviour)
client.get_property(pyuda.Properties.IDLE_TIMEOUT)

# change the timeour mode to idle time instead of total lifetime
client.set_property(pyuda.Properties.IDLE_TIMEOUT, True)

# change the timeout duration from 600s (default) to 30 seconds
client.set_property(pyuda.Properties.TIMEOUT, 30)

```

### Type-casting of returned data

A number of flags exist to force a conversion of returned data to a specific data type. These optionas all default to false which means the original data type from the data source will be returned unless otherwise specified. 

```py

# cast data to double precision floating point numbers
client.set_property(pyuda.Properties.GET_DATA_DOUBLE, True)

# cast dimension data to double precision floating point numbers
client.set_property(pyuda.Properties.GET_DIM_DOUBLE, True)

# cast time data to double precision floating point numbers
client.set_property(pyuda.Properties.GET_TIME_DOUBLE, True)
```

### Ignoring dimension data

UDA usually returns array data in a rich structure containing the data itself along with labels, units, and dimension data. Dimensions could be the time points the data was recorded at for a 1D array, or perhaps time and 2 position vectors for a 3D array. 

An option exists to request just the data itself and not any dimension values. The default behaviour is dimension data is always returned to the client where it exists. 

```py
client.set_property(pyuda.Properties.GET_NO_DIM_DATA, True)

```

### Dimension compression

Dimension data is often evenly spaced, such as time samples at a fixed rate. Instead of sending every value, the server can send a small model, a start value and a step, and the client library rebuilds the full array when the data arrives. This makes responses smaller and is invisible to your code: you always get the full dimension array back.

#### Behaviour from protocol version 11

When both the client and the server use protocol version 11 or later:

- **Compression is lossless.** The server only compresses a dimension if the client will rebuild every value bit-for-bit identically. Otherwise the full array is sent. Most evenly spaced data, including data made by `numpy.arange` and `numpy.linspace`, still compresses.
- **You can switch it off.** With `NO_DIM_COMPRESSION` set, the server always sends dimension data as full arrays.
- **Models are checked.** Some plugins supply their own compressed dimension model. The server checks it before sending and returns an error rather than bad dimension data. The client also checks a model before rebuilding it, and reports a specific error (codes 44 and 45) instead of a generic protocol error.

```py
# always receive dimension data as full arrays
client.set_property(pyuda.Properties.NO_DIM_COMPRESSION, True)
```

```cpp
client.setProperty(uda::PROP_NO_DIM_COMPRESSION, true);
```

```c
udaSetProperty("noDimCompression");
```

You might switch compression off to compare data from different sources exactly, or while investigating a suspected problem with dimension data. With lossless compression there is normally no need to.

#### Older clients and servers

- **Before protocol version 11**, compression was always on and could not be switched off. Each rebuilt value could differ from the original by a few units in the last place, and the error could grow along long arrays. Some plugin-supplied models were also sent and rebuilt without any checks.
- **An older client talking to a newer server** still gets compressed dimensions, but only where the older client's own rebuilding method reproduces the values exactly. It cannot switch compression off, because older clients do not send that option.
- **A newer client talking to an older server** gets the older behaviour. Setting `NO_DIM_COMPRESSION` has no effect.

## TODO: The get and put APIs

### TODO: calling plugin functions

### TODO: subsetting syntax
