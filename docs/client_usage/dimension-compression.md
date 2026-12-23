---
layout: default
title: Dimension compression
nav_order: 5
parent: Using the UDA client
---

# Dimension compression

Dimension data is often evenly spaced, such as time samples at a fixed rate. Instead of sending every value, the server can send a small model, a start value and a step, and the client library rebuilds the full array when the data arrives. This makes responses smaller and is invisible to your code: you always get the full dimension array back.

## Behaviour from protocol version 11

When both the client and the server use protocol version 11 or later:

- **Compression is lossless.** The server only compresses a dimension if the client will rebuild every value bit-for-bit identically. Otherwise the full array is sent. Most evenly spaced data, including data made by `numpy.arange` and `numpy.linspace`, still compresses.
- **You can switch it off.** With `NO_DIM_COMPRESSION` set, the server always sends dimension data as full arrays.
- **Models are checked.** Some plugins supply their own compressed dimension model. The server checks it before sending and returns an error rather than bad dimension data. The client also checks a model before rebuilding it, and reports a specific error (codes 44 and 45) instead of a generic protocol error.

The lossless guarantee covers arrays that the server compresses. A model supplied by a plugin for a 64-bit integer dimension
can lose precision once its values pass 2^53, and `NO_DIM_COMPRESSION` does not avoid that, because the server expands the
model with the same arithmetic. See
[Arguments and returning data]({{ '/plugins/arguments-and-data/' | relative_url }}) for plugin authors.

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

## Older clients and servers

- **Before protocol version 11**, compression was always on and could not be switched off. Each rebuilt value could differ from the original by a few units in the last place, and the error could grow along long arrays. Some plugin-supplied models were also sent and rebuilt without any checks.
- **An older client talking to a newer server** still gets compressed dimensions, but only where the older client's own rebuilding method reproduces the values exactly. It cannot switch compression off, because older clients do not send that option.
- **A newer client talking to an older server** gets the older behaviour. Setting `NO_DIM_COMPRESSION` has no effect. A newer client decodes evenly spaced dimensions as `start + i*step`, where an older client accumulated the step, so values from a 2.9.3 server can differ from what 2.9.3 clients show in the last few bits. See [Protocol 11]({{ '/protocol/protocol-11/' | relative_url }}) and [Dimension compression in the protocol]({{ '/protocol/dimension-compression/' | relative_url }}).

