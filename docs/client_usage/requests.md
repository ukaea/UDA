---
layout: default
title: Request syntax
nav_order: 3
parent: Using the UDA client
---

# Request syntax
{:.no_toc}

Every `get` takes two strings, a signal and a source. The server's plugins decide what they mean;
these are the forms the client library and server recognise.

## Contents
{:.no_toc}
1. TOC
{:toc}

## Calling a plugin function

```
plugin::function(name=value, name=value, /flag)
```

```sh
uda_cli -h uda.example.org -p 56565 --request "help::services()"          # list the server's plugins
uda_cli -h uda.example.org -p 56565 --request "testplugin::help()"       # a plugin lists its own functions
```

```py
client.get("testplugin::sleeptest(seconds=2)", "")          # name=value arguments
client.get("bytes::read(path=/data/file.txt)", "")           # a plugin that reads files
```

- The text before `::` names a plugin registered in the server's plugin configuration; `help::services()`
  lists them and gives an example call for each.
- Arguments are `name=value` pairs, and a name with a leading `/` is a boolean flag (PyUDA's `get_file` sends
  `bytes::read(path=..., /opaque)`).
- Which functions exist, and what they return, is defined by the plugin.
- An unknown plugin fails with `Error locating data plugin` and an unknown function with the plugin's own error.

## Signals and sources

```
signal
ARCHIVE::signal
```

When the signal is not a plugin function call, the server looks it up by name in the data source it is
configured with, and `source` selects the data to read (a shot or file, say). That is server-specific and
is not covered here: ask the administrators of the server you use. How such names are resolved depends on the data-archive plugin.

## Subsetting

A subset in square brackets after the signal or function is applied on the server, so only the part you
ask for is sent:

```py
c.get("testplugin::array1dtest()[10:20]", "").data   # [10. 11. ... 19.]     start:end, end not included
c.get("testplugin::array1dtest()[0:10:3]", "").data  # [0. 3. 6. 9.]         start:end:stride
c.get("testplugin::array1dtest()[::25]", "").data    # [ 0. 25. 50. 75.]     omitted bounds mean the whole range
c.get("testplugin::array1dtest()[5]", "").data       # [5.]                  one element
c.get("testplugin::array1dtest()[90:]", "").data     # [90. ... 99.]
c.get("testplugin::array1dtest()[*]", "").data       # [0. ... 99.]         * as a whole component: all of that dimension
```

With several dimensions the components are separated by commas, one per dimension, and `*` leaves its
dimension whole: `[*,3]` takes index 3 along the second dimension, as `[:,3]` does.

Two forms do not do what they may suggest:

* **An empty component is index 0, not the whole dimension.** On data with two dimensions `[1,]` means `[1,0]`, one
  element, and `[,1]` means `[0,1]`. Write `[1,*]` for all of the second dimension. A dimension left out
  altogether, with no comma, is whole: `[1]` is the same as `[1,*]`. (The server function `SS::SUBSET` refuses an empty
  component with an error.)
* **A single negative index does not work.** `[-1]` fails with `start must be before end`, or gives an empty selection if the
  dimension has length 1. A negative bound of a range counts
  from the end, so write `[-1:]` for the last element and `[-2:]` for the last two.

The dimension values are subset in step with the data. A malformed subset fails the request:
`[1:2:3:4]` gives `Invalid number of elements in subset operation` and `[0:10:0]` gives
`stride must not be zero`. More about index checks: [API changes]({{ '/api_changes/' | relative_url }}).

The server function `SS::SUBSET("signal", [subset], reform, function="name(argument)")` can also remove the dimensions of length 1
(`reform`) and then apply a function, in that order. The `dim_id` of a function therefore counts the dimensions that the
selection and `reform` leave, from 0: on data with two dimensions,
`SS::SUBSET("signal", [2], reform, function="minimum(dim_id=0)")` works along what was the second dimension, and `dim_id=1` is refused.

Subsetting needs data of a numeric type: on character data (`testplugin::test2()`) it fails with
`Invalid data type for sub-setting operation!`. For data of rank 2 or more, check how the brackets map to dimensions against your own data first.
