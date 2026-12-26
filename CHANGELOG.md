# Changelog

This file lists what to check when upgrading. The client API and ABI changes are listed in
[docs/api_changes.md](docs/api_changes.md), and each release's full notes are its GitHub release text.

<!-- set version/date at tag -->
## 2.10.1 (unreleased)

A patch release: no protocol, plugin interface or ABI change. Some of the fixes change what an existing program sees.

### Returned values that change: check earlier results

Earlier releases returned these values wrongly without an error. These fixes are in the server, so they take effect when
it is upgraded, except those for uncertainties and for puts and several servers, which are in the client, and those for
`char` data, which are in both. See also "Native `long` data" under "Client users".

**Puts in a program that uses several servers: a get could return the data of the previous server.**
- When a program without TLS had read from one server, set another, and made a put (`idamPutAPI`, `idamPutListAPI`, or the
  put functions of the wrappers), the put went to the new server, but the following gets went to the previous one, without an
  error. If that server had gone, the first get failed. They now go to the server that was set last. Requests with
  `idamClientAPI`, `idamClientFileAPI` and `idamClientMDS`, which the Fortran and IDL wrappers use, had the same effect.
  Earlier releases have this fault too.
- `putIdamServerSocket()`, which goes back to a connection that is still open, was ignored by gets: they stayed with the
  connection that the last get of the thread had used. They now follow it, as puts do. If the connection is not open, the next
  get now fails with an error, once.
- These calls now wait for a request in another thread to end, and a thread goes on with the server that it used last, as for
  gets. They can still be called between `udaLockThread()` and `udaUnlockThread()`.
- Check the results of programs that use more than one server and also put data. The fix is in the client: upgrade it.

**A server without `UDA_API_DELIM`: a request that names the server's own device could return the data of number 0.**
- This concerns servers that have `UDA_DEVICE` set but not `UDA_API_DELIM`. All releases from 2.2.6 or earlier up to
  2.10.0 are affected. The fix is in the server.
- For a source such as `MAST::12345/7`, where `MAST` is the server's own device, the plugin got the number 0, no pass and no
  device name. The request could succeed with the wrong data. `MAST::PLUGIN::function()` was refused. Both are now read as they
  are by a server with `UDA_API_DELIM`. A source without the device, such as `12345/7`, was always read correctly.
- Without `UDA_API_DELIM`, the server also cut its device name off the start of a longer name: `MASTER.nc` became `ER.nc`,
  and `MASTER::12345` was read as the device `ER`. Such a name is now left as it is.
- **`MAST12345`, without a delimiter, is therefore no longer read as 12345 by such a server, but refused**, as by one with
  `UDA_API_DELIM`. Write `MAST::12345` or `12345`.
- Check results that were read from such a server with its device name in the source.

**Calibrations and time offsets applied by the server: returned values change.**

This concerns signals with a calibration or a time offset in the metadata catalogue, or in the XML of a composite signal.
Data that the server calibrates in no way are not affected. To read a signal without its calibration, set the
`get_uncal` property; `get_notoff` leaves out the time offset, and `get_asis` all corrections.
- *Dimensions that a plugin supplies in a compressed form.* The factor of a calibration was applied to the spacing of
  the coordinates but not to where they start. The coordinates are now those of the same dimension sent as an array:
  integers exactly, floating point coordinates within rounding. For the coordinates 10, 12, 14, 16 with factor 3 and
  offset 1, earlier releases returned 11, 17, 23, 29 (or, for a dimension of two domains, 11, 17, 15, 21); now they are
  31, 37, 43, 49. **If the offset in a catalogue entry was chosen to make up for this fault, correct the entry when you
  upgrade the server.** This fault did not affect dimensions supplied as arrays, and compressed dimensions of one domain
  that start at 0 change at most by rounding.
- *`invert`.* An `invert` attribute of a dimension's calibration was ignored if the dimension came in a compressed form,
  or if the calibration had no factor or offset. It is now applied to floating point dimensions. For integer data and
  dimensions, whose inverse the type cannot hold, it was ignored, and **such a request now fails with an error**.
- *Integer data and dimensions: a new error in place of wrong values.* The server dropped the fraction of the factor and
  of the offset before it used them, so for the values 1, 2, 3, 100 a factor of 0.5 gave 0, 0, 0, 0, and a factor of 2.7
  gave 2, 4, 6, 200. An integer type cannot hold the right values, so **such a request now fails with an error** that
  names the factor and the offset. Read the signal with `get_uncal` and apply the calibration in the client, or have the
  signal supplied as floating point data. Floating point data are not affected.
- *Integer data and dimensions: whole numbers.* A calibration in whole numbers is exact, also for 64-bit values. A
  negative offset on `UDA_TYPE_UNSIGNED_INT`, `UDA_TYPE_UNSIGNED_LONG` or `UDA_TYPE_UNSIGNED_LONG64` values, which had no
  effect on some platforms, is applied. So is a negative factor or offset on `UDA_TYPE_CHAR` values, which could give wrong
  values from a server on Linux arm64. A result beyond the range of the type, which used to wrap round (200 for
  `UDA_TYPE_CHAR` as -56), is an error. The same holds for time offsets.
- *Time offsets of integer dimensions.* The fraction of a time offset, or of the interval of a new time axis, was dropped
  or rounded, so the coordinates were wrong. **Such a request now fails with an error**; read the signal with
  `get_notoff`. A small offset on a dimension that a plugin supplied as a start and a spacing, with values beyond 2^53,
  was lost, and is now applied.
- **Known issue:** a calibration with the target `error`, `aserror` or `all` treats uncertainties as if they were values:
  it adds the offset to them and inverts them, as in earlier releases. This includes the dimension calibrations with only
  an `invert`, which are now applied. Read a signal with such a calibration with
  `get_uncal` if you need its uncertainties.

**Time offsets and calibrations of 64-bit integer dimensions.**
- The server ignored the time offset of a signal when its time dimension was `UDA_TYPE_LONG64` or
  `UDA_TYPE_UNSIGNED_LONG64`, without an error, unless a plugin supplied the dimension as a start and a spacing. It now
  applies the offset. If a coordinate would leave the range of the type, the request fails with an error.
- A dimension calibration was ignored in the same way for some of the compressed forms in which a plugin can supply a
  dimension. It is now applied.

**`SS::SUBSET` of data with two dimensions: returned values change.**
- A selection in more than one dimension was ignored without an error, and the whole array was returned, unless each
  part was `*` or `#`. All releases from 2.6.0 to 2.10.0 are affected. For data of 4 by 3 values,
  `SS::SUBSET("...", [1:3, 0:2])` returned all 12 values; it now returns the 2 by 2 that were asked for, as `...[1:3, 0:2]`
  always did. The same holds for a selection in one of the dimensions, such as `[*, 1]`. **Check results obtained with
  such requests, and programs that made the selection themselves afterwards.**
- A part that does not fit the data, such as `[*, 7]` here, returned the whole array too, and is now an error.
- Selections with one part, such as `[1:3]`, and the form `...[1:3, 0:2]` were not affected.

**`SS::SUBSET` with the client property `get_asis`: returned values change.**
- The selection, `reform` and `function` were ignored without an error, and the whole of the data was returned:
  `SS::SUBSET("...", [1:3])` gave all the values, for data with any number of dimensions. They are now applied, and what
  cannot be applied is an error. The corrections of the signal are still left out, as `get_asis` asks. **Check results obtained
  with such requests.** The form `...[1:3]` was not affected.

**Structures of the same name in one batch: returned values change.**
- Requests in one batch whose plugins give the same name to structures with different layouts each get their own data. The
  later ones had been read with the first layout, and gave wrong values with no error. This needs only the server upgraded.
  Replies to batches of structures are smaller, because each structure is sent with the types of its own request only.
  For netCDF groups, the names of the structure types are now the same in a batch as in separate requests. When a name
  occurred again in a later request, a number was added to it (`g_0`), which C and C++ clients can see. The names of the
  groups and variables themselves do not change.

**Functions of `SS::SUBSET`: `dim_id` is no longer ignored.**
- `minimum`, `maximum` and `count` always worked along the first dimension, number 0, whatever `dim_id` said. They now use
  the dimension that it names. For the 4 by 3 values 0, 1, 2, 3 | 4, 5, 6, 7 | 8, 9, 10, 11 (the first dimension varies
  fastest), `function="minimum(dim_id=1)"` returned 0, 4, 8, the minimum along dimension 0; it now returns 0, 1, 2, 3.
  **Check requests with a `dim_id` other than 0.** Without `dim_id` nothing changes.
- A `dim_id` that is not the number of a dimension of the data (-1, 2 or `x` here) is refused with an error. It was
  taken as 0.
- `dim_id` counts the dimensions left after the selection and `reform`. For the values above,
  `SS::SUBSET("...", [2], reform, function="minimum(dim_id=1)")` returned 2, the right value, because `dim_id` was ignored.
  It is now refused, as `reform` leaves one dimension, number 0: use `dim_id=0`, or no `dim_id`.
- When `minimum`, `maximum` or `count` removes a dimension, the number of the time dimension is corrected. It could name
  the wrong dimension, or one that no longer existed.

**Functions of `SS::SUBSET`: other wrong results.**
- `minimum` and `maximum` returned the first uncertainties of the original data with the result, where they do not belong.
  The result now has none, unless the data have an error model.
- `minimum`, `maximum`, `abs` and `const` returned data of a type other than `float` or `double` unchanged, with no error.
  They now refuse them. `abs` still accepts unsigned integers, which it need not change.
- `const(value=1.5e3)` gave 0, as did any value with an exponent. It now gives 1500. A `value` that is not a number,
  which also gave 0, and a `dim_id` of `order` that is not a number, which was ignored, are errors.
- An argument that a function does not know, or one without a name, is refused with an error. It was ignored:
  `minimum(dim=1)` and `minimum(1)` worked along dimension 0, and `const(3)` gave 0. `minimum`, `maximum`, `count` and `order`
  take only `dim_id=number`, `const` only `value=number`, and `abs` and `rotateRZ` nothing. The name of the argument may be in
  upper case.
- `order(dim_id=...)` with a number that is not that of a dimension is refused. -1 still means that there is no time dimension.

**Minimum and maximum of one-dimensional data: valid requests could return a wrong value.**
- `SS::SUBSET(..., function="minimum(...)")` and `maximum(...)` of data with one dimension could return an unrelated
  number, with no error. In tests a server on macOS returned wrong values for arrays of up to 1000 elements
  and right ones from 20000 elements, and a server on Linux (arm64, glibc) returned the right value for every size.
  The defect is in the code for every platform, so upgrade all servers, and check results obtained from a server on
  macOS, or on a system with another C library. Data with two or more dimensions were not affected.

**Members of structures: `SS::SUBSET(..., member="...")`.**
- Extracting a member often ended the server process, and only members of type `double` arrived with values. Members of
  every numeric type, and fixed-size arrays of them, are now extracted.
- For an array of structures whose member is an array, the values now follow the dimensions of the result: that of the
  structures comes first and varies fastest. They were in another order than the dimensions said.
- Any other member (a pointer, a string, a nested structure) is refused with an error.
- A name that the structure does not have is refused with an error that gives the name. With `[*]` the whole structure was
  returned. The name is case sensitive and cannot be a path to a member of a nested structure.
- `[0]` of a single structure without dimensions returned the structure; it now returns the member.

**Uncertainties generated by the client: returned values change.**
- When the server sends an error model instead of error values, the client computes the uncertainties. Those of a
  coordinate were computed with the signal's model and data type instead of the coordinate's own, and both those of the
  signal and those of the coordinates were converted wrongly, so most values were wrong, with no error reported. They
  now follow the model, for every numeric type, symmetric and asymmetric. Results computed from such uncertainties with
  earlier releases should be checked. Uncertainties sent by the server as values were not affected.
- As before, uncertainties have the type of the data they belong to, so for integer data they are truncated to whole
  numbers. One too large for the type is now limited to the largest value of the type.
- A model that cannot be applied (for example, with the wrong number of parameters) gives zeros instead of unset values.
- With the `get_synthetic` property set, data with an error model are returned as they are when no synthetic data can be
  generated. Before, the call could crash the program.
- Memory handling in this code is more robust.

**`char` values read as `float` or `double` on Linux arm64: returned values change.**
- *Client.* A negative value of type `UDA_TYPE_CHAR` was returned 256 too high (-1 as 255) by the functions that convert data,
  coordinates or their uncertainties to `float` or `double`, such as `getIdamFloatData`, `getIdamDoubleDimData` and
  `getIdamFloatError`. Uncertainties that the client computes from an error model were computed from the wrong value too. No
  error was reported. **Check results obtained this way on Linux arm64,** and on any other platform where the C type `char`
  is unsigned. Clients on x86-64 and macOS were not affected.
- *Server.* A server on such a platform made the same error, for any client, when the client property `get_dimdble` or
  `get_timedble` was set and a plugin supplied a coordinate of type `UDA_TYPE_CHAR` in a compressed form other than a
  start and a spacing.

**Errors of data and dimensions that have none: returned values change.**
- Data and dimensions without errors give errors of 0 from the client library for these types too: string data, for which
  `getIdamError()` returned an array that was never set, and dimensions of type `char`, for which the errors were 32.

**Errors of data that the function `rotateRZ` reorders: returned values change.**
- This function exchanges two dimensions of data with three. A metadata plugin can ask for it in the subset that it gives with
  a signal; `SS::SUBSET` and composite signals refuse such data. It left the errors of the data in their old places, so they
  belonged to other values. The errors now move with their values. The data and the dimensions were right, and do not change.
- Errors that are strings, structures or complex numbers are refused with an error.

### Server administrators

- **The server no longer opens a file or runs a program to find a file's format.** The format comes from the
  `FORMAT::path` form, the database record for a generic request, or the name's extension (the plugin table, then the
  built-in list, including the two-digit numeric suffix for IDA3). Everything that resolved by name before resolves the
  same way.
  - A name with no extension and no explicit format, which used to be identified from the file's contents, is now refused
    with an error that shows the explicit form, for example `NETCDF::/path/to/file`. Add the format to such requests.
  - A source that is only a server-side variable, such as `$MY_FILE`, also needs the explicit form now, even if the
    variable's value has an extension, because the format is decided from the name as sent.
  - `UDA_DUMP_NETCDF` and `UDA_DUMP_IDA` are no longer read by the server itself.
- **The server now limits how long a client may take to connect.** The whole handshake, from the start of the
  connection's server process until the server has sent its first reply, has 30 seconds, on TLS and plain connections:
  the TLS negotiation, the client's first message, the check of a bearer token (with its requests to the identity
  provider) and the reply. A peer that sends nothing, stalls or sends slowly is disconnected and its server process
  ends. Before, such a peer could hold a server process for as long as it liked.
  - `UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS` changes the limit (1 to 3600). Any other value logs a warning and leaves it
    at 30. It cannot be turned off.
  - Each such disconnection is logged as an error and recorded in `refused_requests.log` (servers built with TLS or
    OIDC) with the new `reason_code` `HANDSHAKE_TIMEOUT`. One that happens while the server is sending its reply has the
    new `stage` `server_block`.
  - A server that is stuck in something it cannot interrupt when the time is up, such as a name lookup while DNS is down,
    is ended 2 seconds later. It then exits with status 142 and writes `handshake not completed` to standard error, and
    there is no refusal record. With libcurl older than 7.87 (Rocky Linux 8 has 7.61) a stalled lookup of the identity
    provider ends in this way.
  - Nothing changes once a client has connected: an idle session lasts as long as before.
- **On a TLS connection the idle limit now also applies when a client stops part of the way through a request.** Before,
  the server could wait for the rest without a limit. Plain connections already behaved this way. The limit is still the
  one that the client asks for (600 seconds unless it is changed).
- **systemd no longer keeps failed connection instances.** `uda@.service` now has `CollectMode=inactive-or-failed`, so
  refused or timed-out connections do not pile up in `systemctl --failed`. The journal still records each one. It needs
  systemd 236; older versions ignore the setting with a warning. If you keep your own copy of the unit, add the line.
- **Clients that use protocol version 6 or older do not work.** Their requests have failed since UDA 2.5.0 (2021), and
  the server process for the connection crashed. It now refuses the request, closes the connection when the
  client ends its session, and ends normally; the client reports a general protocol error. The remaining code for them
  will be removed in UDA 3.0.
  Every client since UDA 0.2.0 (2017) uses version 7 or later, so only programs built from older sources, such as IDAM,
  are affected: rebuild them with a current UDA release. At log level `WARN` the server logs a warning containing
  `UNSUPPORTED CLIENT PROTOCOL` for each such connection, with the client's address and user name. To count them, search
  for `>> UNSUPPORTED CLIENT PROTOCOL: client`, because a user name can contain the words too.
- **The server's records of requests and errors in `Error.log` and `Access.log` are now one line each.** Control characters
  in the text of a request, the user name or an error message, such as a line end or a tab, are written as spaces. All
  other characters, including UTF-8, are written as before. Lines that plugins log themselves do not change. Check
  scripts that parse these logs if they rely on such characters.
- The server no longer sends a dimension as a compression model that the client then refuses with error 44. It could
  happen to `float` and `double` axes that reach the largest values of the type. Such an axis is now sent as an array,
  unless another model passes the client's check and gives exactly the same values.
- A request that comes without a delimiter is read with `::`, the default, if the server has no `UDA_API_DELIM`.
- The arguments of a function in a request cannot be separated by a control character that the server uses itself: such a
  request is refused with an error.
- Values that the source of a request gives for the arguments of a function, as in `12345/a,b`, are read correctly if no
  argument uses them, and also if several arguments use the same one, provided that the source gives at least as many
  values as there are arguments that ask for one. An argument that asks for a value by a number higher than the source gives
  is refused with an error.
- Values into which others are put (`a='x=$b'`) are limited to 10239 characters each, the length of a signal, and 163840 for
  all the values of a request. A request that goes beyond is refused with an error.
- **A failed item in a batch request is no longer hidden.** See "Batch requests" below: the fix is in the server, so
  clients see it only when their server is upgraded.
- **An error that a plugin records with code 0 is sent with another code**: the plugin's own return value if that is
  positive, or else 999 (in an `idamGetBatchAPI` call where the plugin returned 0, the code of a later item that also
  failed). The request failed before too, even when the plugin returned 0 and valid data, but `getIdamErrorCode` gave 0.
  What a client returns for the failure changes to minus the new code, for example -999:
  - a get and `idamGetBatchAPI` returned -16000 (-14000 in the fat client);
  - `idamGetBatchAPIEx` with `UDA_BATCH_RAISE` returned -2 and did not say which request failed. It now does. With
    `UDA_BATCH_COLLECT` nothing changes.

  C++ programs get an exception from `Client::get` once the server is upgraded, also with a client that is already
  installed. They got an empty `Result`.

  A plugin should record its errors with a code other than 0, and use the log for what is not an error.
- **A plugin's result with an invalid error model is refused.** See "Validation of error models" below.
- **Native `long` values that 32 bits cannot carry are sent under another type, and an uncertain `long` in a put from an
  older client is refused.** See "Native `long` data" below, also for a server that reads from an older one.
- `BYTES::size` now reports the size of a file of 2 GiB or more correctly, as a `LONG64` scalar. A `LONG` travels as 32 bits,
  so the size was cut and returned as a success. Smaller files still give a `LONG`.
- Plugins: `setReturnData` now counts the elements of every dimension, and one for a scalar. With a rank of 2 or more it
  counted only the first dimension, so the client received part of the data; with a rank of 0 the count was undefined.
  It returns an error for more elements than a data block can describe, for a negative rank or extent, and for a size in
  bytes that does not match: smaller than the rank and shape need, or larger than one element for a rank of 0 (strings
  excepted). An array passed with a rank of 0 has to give its rank and shape. This includes `CAPNP` and `OPAQUE` data: a
  plugin that returns such a block of bytes with a rank of 0 must now give a rank of 1 and the number of bytes as the shape.

**Checks of what is received, structured data and puts.**
- A server on macOS refuses to send a structure with an `unsigned long long` field, and any server logs a warning for a
  structure field that UDA does not transfer. See "Structured data" under "Client users".
- The client and server check the counts, sizes and structure layout in what they receive before using them. A message
  that is not consistent is refused with an error, and so is a reply with fewer data blocks than requests.
  This includes a structure definition whose fields overlap, an array whose shape has more elements than its count, and a
  member whose type is named as one with larger elements than its data.
- The netCDF plugin defines overlapping fields when its non-pointer option (`NC_NOTPOINTERTYPE`) is set and a group
  attribute that is not text has more than one element. The data already arrived wrong, and is now refused with "Received
  structured data is not valid!". Leave the option unset, which gives those attributes as pointers, or fix the plugin.
- After structured data passed on as a file with a size of an exact multiple of 100 kB, the next request on the
  connection could fail. A server or client of an earlier version that sends such a file still has the fault. A file that
  the sender cannot read to its end is now refused by the receiver, also by one of an earlier version.
- `parseIncludeFile()` reads structure members that are arrays of more than one dimension. It crashed. The server does not
  call it: this concerns plugins that do.
- Structured data that is refused as nested too deeply no longer lowers the depth allowed afterwards.
- Several put requests in one message are each received with their own data. The server had given all of it to the first.

**Composite signals: errors of a replaced dimension.**
- When a composite signal takes one of its dimensions from a dimension of another signal, the errors of that dimension
  now arrive with it. They were lost before. The fix is in the server.

**Composite signals and subsets: arguments that do not fit the signal.**
- A time offset is refused with an error if the signal has no dimension with the number given for its time dimension, and
  so is a replaced dimension whose `to_dim` or `from_dim` does not exist.
- A subset is refused with an error if it asks for the last element (`#`) of an empty dimension, or for the count of a
  dimension that the signal does not have. So is the minimum or maximum of an empty selection, which has no value.
- A subset function whose argument has no `=` or no closing `)` is refused with an error.
- Asymmetric errors (`aserror`) of a composite signal, or of one of its dimensions, are refused with an error unless
  there are upper errors (`error`) of the same data type. Without them the request ended the server process, and with
  another type wrong error values could arrive. The two types must be the same, also for integer types of the same size:
  supply both with one type.
- When a composite signal replaces the upper errors of a signal or dimension, the lower errors that came with the old
  ones no longer remain.
- A time offset or a replaced dimension leaves a signal without data, such as that of an empty pulse, as it is. If the
  signal had no dimensions either, the request ended the server process.
- An error model with an empty `<params/>` element is accepted, as one without parameters.
- `reform` removes every dimension of length 1 when there are several.
- Memory handling is more robust in these cases.

**Subsets of a result that is not complete.**
- A subset of an array that a plugin did not supply is refused with an error, and the connection goes on. This covers the
  data, the values of a dimension, and a result with a rank but no dimensions.
- A subset is refused with an error when the data are shorter than their dimensions, that is, when the lengths of the
  dimensions multiply to more than the number of values. So are the functions `minimum` and `maximum`. More values than the
  dimensions need are accepted, as before.
- The function `rotateRZ` is refused with an error unless the number of values is exactly what the dimensions need.
- **Such requests could succeed before, and are now errors.** The values that they returned cannot be relied on. The fault is in
  the plugin: for each result it must supply the arrays that it declares, and set `data_n` to the product of the `dim_n` of
  all dimensions.

**`SS::SUBSET`: memory of refused requests.**
- The server did not release a small amount of memory for each `SS::SUBSET` request that it refused, or that was made with the
  client property `get_asis`, so a long session with many of them kept growing. It now releases it.

**Composite signals from a metadata plugin: memory.**
- For each request for a composite signal that a metadata plugin defines, successful or not, the server did not release the data
  of the signal's own first read, so a long session kept growing by the size of that data. It now releases it. The values
  returned do not change.

**Dimension calibrations.**
- Memory handling is more robust when the server calibrates a dimension that a plugin supplied in a compressed form. The
  values can change too: see "Calibrations and time offsets applied by the server" above.

**`UDA_PRIVATE_PATH_TARGET`: paths that do not fit.**
- A file path that is too long once its start has been replaced by `UDA_PRIVATE_PATH_SUBSTITUTE` is refused with error 18001. Memory
  handling is more robust. Paths that fit are replaced as before.

### Client users

**Symbolic links in file paths.**
- The client finds the target of a symbolic link itself and no longer runs a command for it. A link is now also resolved when
  its directory has a space or another special character in its name; its path was sent as it is.
- As before, only an absolute target replaces the path, and `$NAME` in a file name is replaced from the environment to find
  the link. A wildcard in the value is now taken literally. If the variable is not set, the path goes to the server as it
  is; it could be replaced by the target of a link with another name.
- If the target is too long for a path (1023 characters), the path of the link is sent as it is. The target was cut, or not
  used.

**Second host.** The change to `UDA_HOST2` could fail with an error on some systems (seen on Rocky 8) when that is a host
name. All releases from 2.2.4 to 2.10.0 are affected. The fix is in the client.

**Connections made at a later attempt.** A connection that the client made after the server had refused an earlier attempt was
taken for a failure on Linux: the request failed, or went to the second host (`UDA_HOST2`) if one was set. The connection is
now used.

**TLS: a client that asked for TLS keeps using it for every connection.**
- When TLS is asked for by an `SSL://` host name or by an entry of the host list, this now holds for every connection the
  client opens to that host, until a host is set again. pyuda's `Client.test_connection` keeps to it too. The fix is in the
  client: upgrade it.
- Setting the host again without the prefix means a connection without TLS, from the next request on, unless the host list
  or `UDA_CLIENT_TLS_MODE` asks for it.
- **Saving the host and setting it again later loses the request for TLS.** Once the client has tried to connect,
  `getIdamServerHost()`, `Client::serverHostName()` and `pyuda.Client.server` return the name without the prefix, as
  before, so `pyuda.Client.server = saved` then connects without TLS. Set the host with its `SSL://` prefix each time, or
  set `UDA_CLIENT_TLS_MODE` to `mutual` (what the prefix means) or `server`, which applies to every host.
- The host list is read again for each new session, so the port and the certificates of an entry apply to every one. If one
  host has several entries, the client stays with the one whose alias was given.
- After `closeAllConnections()` on a TLS connection, a request to a server without TLS works.
- After `closeAllConnections()`, the client no longer uses the number of the closed socket, which by then can belong to a
  file that the program has opened.
- When a program with several threads asks for TLS, all its threads use the server that was set last, and its other
  connections are closed, also if the connection with TLS fails. Between servers without TLS nothing changes: each thread
  goes on with the server that it used last.
- A server set while another thread makes a request is kept.
- Setting the same server again between two requests no longer makes a server older than 2.10 refuse the next request.

**Batch requests: a silent failure is now an error.**
- `idamGetBatchAPI` and the policy-less `get_batch` returned success, with an empty result for the failed item, when an
  item failed without recording an error message and a later item succeeded. The call now fails with an error, as it
  already did when the last item failed. The fix is in the server (and in the fat client), so it needs the server
  upgraded. Batches with an error policy (`idamGetBatchAPIEx`) already reported this correctly.

**Failures reported without an error code.**
- C++ wrapper: `Client::get` returned an empty `Result`, without an exception, when a request failed with error code 0. It
  happened when a plugin recorded an error with code 0, and when the client could not open its log files. It now throws.
  `Client::get_batch` already did.
- After a plugin recorded an error with code 0 for a request that returned structured data, the next request on that
  connection failed. The server no longer sends the data of a failed request. A new client also closes the connection
  after such a reply from an older server, and reconnects for the next request.

**Metadata of each request (`get_meta`): memory.**
- A client that sets the property `get_meta`, which is off by default, did not release about 100 kB for each successful
  get, or for each call of `idamGetBatchAPI`, so a long session kept growing. It now releases it. The metadata returned do
  not change. For the fat client, see the known issues.

**TLS connections: the environment is no longer changed.**
- A client or server that uses TLS set the environment variable `UDA_SSL_INITIALISED` when it connected and removed it when
  it closed the connection. In a program with several threads this could crash another thread that was reading the
  environment, and programs started meanwhile inherited the variable. On Windows, closing a TLS connection could end the
  program. This also applies to the Windows pyuda wheels, but only to connections that use TLS. The variable is no longer
  set or read: remove it if you set it yourself.

**Error of a request the client refuses.**
- When a single get fails before it is sent, for example because the file name is too long, `getIdamErrorMsg` and
  `getIdamErrorCode` now report that failure. They reported the error of the previous reply, or none. The same applies to
  `idamClientAPI` and `idamClientFileAPI`, which the Fortran and IDL wrappers use.
- `idamPutAPI` and `idamPutListAPI` do the same for a put that fails before it is sent.

**Native `long` data: a changed type code, and a new error in place of wrong values.**

These rules apply to data, their errors, and put data of type `UDA_TYPE_LONG` and `UDA_TYPE_UNSIGNED_LONG`; dimensions
have a rule of their own, below. Only 32 bits of each value are sent under these types. A negative `UDA_TYPE_LONG` could
arrive as a positive number (-5 as 4294967291), values that need more than 32 bits were cut without an error, and on
macOS any value could arrive wrong.
- *Sending.* An array that these types cannot carry is now sent under a type that can, so it arrives as it was sent, at
  older clients and servers too: `UDA_TYPE_LONG64` if a `UDA_TYPE_LONG` value is negative or 2147483648 or above, and
  `UDA_TYPE_UNSIGNED_LONG64` if a `UDA_TYPE_UNSIGNED_LONG` value is 4294967296 or above. (Where `long` has 4 bytes, an
  array with negative values is sent as `UDA_TYPE_INT`.) All other arrays keep their type. **Check code that compares the
  type of received data, or of put data in a plugin, with `UDA_TYPE_LONG`,** or that reads it as `long` in the C++ wrapper.
- *Receiving.* A `UDA_TYPE_LONG` array from an older release with a value that could be either negative or 2147483648 or
  above is refused with the error `UDA_AMBIGUOUS_LONG` (18008), which names the side to upgrade: the server for a get, the
  client for a put. Before, a value was returned that could be wrong. In a batch the item fails like any other.
- *Dimensions sent to clients older than 2.10.0.* Such a client reads a negative `UDA_TYPE_LONG` coordinate, or error of
  one, as a positive number (-5 as 4294967291). The server now sends it the array as `UDA_TYPE_LONG64`. Clients from
  2.10.0 on receive the same type as before.
- *Dimensions from servers older than 2.10.0.* The same refusal applies to a dimension, or its errors, received as
  `UDA_TYPE_LONG` from such a server. **A negative coordinate, which used to arrive right, is refused too,** because it
  cannot be told from one of 2147483648 or above, which arrived negative. To read such data, upgrade the server.
  A 2.9.3 server sends a `UDA_TYPE_LONG` axis as an array, to which this applies, if it is irregular, descending, or has
  fewer than four points: 5, 4, ... -4 is refused, though a 2.10.0 client read it correctly. A descending axis with no
  negative value, and none of 2147483648 or above, is read as before, and so is a constant axis or a regular ascending
  one of four or more points, which is sent compressed. A dimension that a plugin supplies in compressed form with a
  list of steps (methods 1 and 3) is also refused if a start or step is negative, even if all its coordinates are
  positive. Servers from 2.10.0 on are not affected.
- *What the client cannot detect.* A value of more than 32 bits that an older release has already cut cannot always be
  recognised. Nor can an uncertain dimension that a 2.10.0 server received from an older server and passed on, because
  the client sees only the version of the server it is connected to. Upgrade both sides, and every server in the chain,
  if such values are possible.

**Structured data: errors that were hidden, and members read wrongly.**
- Reading a structure field of a type that UDA does not transfer in structures is an error. The types are `long`,
  `unsigned long`, `COMPLEX`, `DCOMPLEX` and, for a field held by value, any type the plugin did not declare. The field
  never had the server's value: it held whatever was in memory. Now it is zero, `getNodeStructureComponentData()` and
  the functions that convert a field return null and record an error, and pyuda raises `FieldNotReceivedError` (also an
  `AttributeError`) when the field is read. Receiving the structure and reading its other fields work as before. The
  server logs one warning for each such field it sends. C code that casts the structure must not use the field. In a
  plugin, use `long long`.
- **On macOS, a structure with an `unsigned long long` field is refused with an error** (code 720) that names the
  structure and the field. The server refuses to send it to any client, and the client refuses it from any server. A
  macOS server has always left the field out without saying so, and a macOS client has never read it, so a macOS client
  of a Linux server could get wrong values in the fields after it. This applies to a field that is a scalar, an array or a
  pointer, to a `void` pointer to such data, and to a structure held within another. On Linux nothing changes.
  - Upgrade macOS clients. A macOS client of an earlier version is not protected by upgrading a Linux server: it still
    gets wrong values from such a structure, with no error.
  - What is lost: between two macOS peers the other fields of such a structure could be read before, and now cannot.
    This includes every netCDF enumeration, whatever its integer type, because UDA sends its values as
    `unsigned long long`. It also includes a netCDF group that holds an enumeration, or a variable, an attribute or a
    compound member of type `uint64`.
  - What still works: a `uint64` netCDF variable or attribute read by its own name, and the other variables of the same
    file read one by one. In a batch that collects errors, only the request for such a structure fails.
  - Use `long long` in the plugin, or read the data with a client on Linux from a server on Linux.
- Releasing a structured result that was the last one selected with `setIdamDataTree()`, as the C++ and Python wrappers do
  for each result, no longer affects later reads of other results.
- A request whose structured data or XML document cannot be received now fails with an error. The client had returned a
  handle without the data, with the error only on the handle. This includes data passed between servers as a file: a file
  that arrived incomplete was taken as whole.
- Structure members with the same name, as an attribute and a variable of a netCDF group may have, are now read as one of
  them: the first that is not itself a structure. The type of one could be given with the data of another.
- `getNodeStructureComponentData()` and `getNodeStructureComponentDataCount()` now give the member when a structure has a
  member of its own name that is not a structure, as for a netCDF group with an attribute of the same name. They gave the
  structure, with the type and shape of the member. If the member is a structure they still give the outer one, and its
  type is now null and its rank 0, as for any structure found by its own name.
- A structure member with a dot or slash in its name, which netCDF allows, is read by that name from the structure that has
  it. The name was taken as a path, and could give the type and shape of the member with the data of another.
- Reading a pointer member without data as float, double or short, with the functions that cast it, gives null. It crashed.
- pyuda reads a string in a structure that is a null pointer as `None`, and so a null element of an array of strings. It
  crashed, for example on a netCDF group with a scalar variable.
- C++ wrapper: `TreeNode::atomicArray()` gives a text member as an array of `char`, to be read with `as<char>()`. It gave
  an array of `char*` that took the characters for pointers and read beyond the text.

**C++ wrapper: errors of data with an error model.**
- The first `Result::dim(n, ERRORS)` returned a null dimension when the server sent an error model instead of error
  values. It now returns the errors computed from the model.
- In the same case `Result::hasErrors()` returned false and `Result::errors()` a null pointer. They now report and return
  the errors of the signal computed from the model.

**pyuda: data put to the server, and errors of dimensions.**
- pyuda: 64-bit integers put to the server (`int64`, `uint64`) now arrive complete. On Linux and macOS they were sent as
  32 bits, so larger values were wrong with no error reported. A plugin now receives them as `LONG64` and
  `UNSIGNED_LONG64` instead of `LONG` and `UNSIGNED_LONG`, as it already did for `int64` from Windows clients. Servers
  of earlier releases accept these types.
- pyuda: put now sends the right values for bools (as `int`), for arrays that are not contiguous or not in C order (a slice
  with a step, a transpose), for arrays in the other byte order, and for NumPy string scalars. An array or scalar of a type
  that UDA cannot send, such as `float16`, raises `UDAException`. Memory handling in put is more robust.
- pyuda: `Dim.data` for the errors of a dimension now uses the type of the errors. It used the type of the dimension's
  values, so errors of another type were read wrongly.
- pyuda on Windows: arrays of the `LONG` and `UNSIGNED_LONG` types now have the 32-bit width that the client library
  stores them in. They were read as 64-bit integers. Nothing changes on Linux and macOS.
- pyuda: `cpyuda.put_data` now sends plain Python values: `bool` (as `int`), `int` (as a 64-bit integer), `float`,
  `complex` and `str`. Such calls used to send the request with no data and report no error. Anything else that UDA
  cannot send, such as a list or an integer beyond 64 bits, raises `UDAException`, and so does a string with a null
  character in it, which was cut there. `None` still means a put without data.
- pyuda: put now raises `UDAException` for data with more than 2147483647 elements (characters, for strings), which were cut with
  no error reported; for arrays with masked elements, whose hidden values were sent; and for string arrays that are empty
  or hold a null character. A string array of rank 0 is sent as a string.

**64-bit integer and `char` dimensions.**
- `GET_DIM_DOUBLE` and `GET_TIME_DOUBLE` now return `double` for `LONG64` and `UNSIGNED_LONG64` dimensions that a plugin
  supplies as compression methods 1 to 3. The request succeeded but the type was left as it was. The fix is in the
  server. As documented, a dimension the server holds as a plain array is not converted. Values above 2^53 in magnitude
  are rounded to the nearest `double`, as any conversion to `double` does: do not set these options if you need such
  values exactly, for example nanosecond timestamps.
- `getIdamFloatDimError` and `getIdamFloatDimAsymmetricError` now return the errors of `LONG64` and `UNSIGNED_LONG64`
  dimensions. They left the caller's array unwritten. An irregular `long` dimension with values beyond 32 bits arrives as
  one of these types.
- A client that receives a `char` dimension with values above 127 from a server older than 2.10 still refuses it, but the
  error now says that server version 2.10 or later is required. Such servers send it as a model that a 2.10 client
  cannot read if they were built where plain `char` is unsigned, for example on arm64 Linux.

**Validation of error models.**
- The error model of a result, for the data and for the dimensions, is validated. If a plugin returns one with too many
  parameters, the server fails that request, and in a batch only that item, with an error that says so. A client that
  receives one refuses the reply and says to upgrade the server or correct its plugin. Both use the new error code
  `UDA_INVALID_ERROR_MODEL` (18009). Earlier releases could deliver such a result. **A plugin that sets an error model
  must also set the number of its parameters, 8 at most.** A negative number of parameters, or any number in a result
  without data, still means none, and is now reported as 0. So does a number that is too large where a plugin sets no
  error model.
- Handling of dimensions with asymmetric errors is more robust.

### Installing, packaging and Python

- **GitHub's source archive of a release now builds with the release's version.** The 2.10.0 archive
  (`2.10.0.tar.gz` or `.zip`) builds as 2.9.3.106; see "Known issues in 2.10.0" below. An archive that does not record
  a version (made by `git archive` before git 2.35, or without the release tags) now stops at configure with a message
  that says so.
- **The Python package `uda` requires the `pyuda` of its own version.** Before, it accepted any `pyuda`. `uda` is only
  the old name for `pyuda`: to upgrade `pyuda` alone, uninstall `uda` and import `pyuda`.
- **`pyuda.__version__` is the version of the installed package.** Nothing changes for a release. A development build
  reports, for example, `2.10.0.post5.dev…` rather than `2.10.0.5`. `pyuda.__version_info__` stays numeric.
- **Release candidates** are tagged `X.Y.ZrcN` and published on TestPyPI only (see
  [Test a release candidate](docs/client_installation/python.md#test-a-release-candidate)). Their `.deb` and `.rpm` have
  version `X.Y.Z~rcN`, which the release upgrades, and the `.tar.gz` is `uda-install-X.Y.ZrcN`. The C library and
  the server still report `X.Y.Z`.

### Known issues in 2.10.1

- On Windows clients, some axes of native `long` type give error 44. A fix is planned for 2.11.
- When a composite signal takes one of its dimensions from another signal and the errors of that dimension are
  asymmetric, they are dropped without an error or a warning, as in earlier releases: the dimension arrives with no
  errors. Request the other signal itself to get them.
- Writing structured data (a put of a user-defined structure) is not supported. A server may refuse it, and fields of some
  types (`long`, `unsigned long`, `COMPLEX`, `DCOMPLEX`) can be left out with no error.
- `SS::SUBSET`:
  - Options that are misspelled, in upper case, or followed by a space before the `=`, such as `Reform`, `member = "..."` or
    `function = "..."`, are ignored without an error. Write `reform`, `member="..."` and `function="..."`.
  - `[-1]` is refused, except for a dimension of length 1, where it gives an empty selection. This also applies to the
    form `...[-1]`. Use `[-1:]` for the last element.
  - A second bracket, as in `SS::SUBSET("...", [1:3][2])`, is ignored without an error. Write both parts in one,
    `[1:3, 2]`.
  - `abs` does not swap the upper and lower errors of the negative values.
  - `const` removes the errors of the data but leaves the flag for asymmetric errors set, as in 2.10.0. Do not rely on
    `getIdamErrorAsymmetry()` for its result.
  - `minimum` and `maximum` do not handle NaN: it is skipped, unless it is the first value compared, and then the result is NaN.
- A structure field that is a pointer to a type the plugin did not declare is null at the client, with no error there.
  The server logs a warning. Declare the type in the plugin.
- pyuda: `get()` returns only the first element when a result is an array of structures, without an error. This is so in
  earlier releases too.
- `newoffset()` and `defineField()` place `long`, `unsigned long` and `unsigned long long` fields on multiples of 4 bytes,
  where a C compiler on 64-bit Linux and macOS uses 8. After an `int`, the description then does not fit the C structure,
  and the field and those after it are sent with wrong values. In the plugin, take each offset from `offsetof`, or put the
  8-byte fields first in the structure. `long long` is not affected.
- `getIdamSystemConfig()` always returns null, also when the property `get_meta` is set. This is so in earlier releases too.
- Several threads and several servers without TLS: if one thread sets the server and another thread makes the next request,
  the thread that set it can go on with the connection it used before. It then gets its data from the previous server,
  without an error. This is so in earlier releases too. Set the server before the threads start, or let the thread that
  sets it make the next request, before any other thread does. With one thread, or when TLS is asked for, this does not
  occur.
- A plugin that reports success but leaves out the data, the values of a dimension, or all the dimensions of a result with a
  rank above 0 ends the server process of that connection when the result is read without a subset. The client gets an error
  that no data arrived. This is so in 2.10.0 too. In the plugin, supply every array that the result declares, or report an
  error. For a result without dimensions, set the rank to 0.
- The fat client crashes when it reads structured data. Earlier versions do too. Read it through a server.
- When the server fails part way through sending a result, the client waits, with no error, until the server reaches its idle
  limit: 600 seconds, unless the client sets another. Examples are structures nested through pointers more than about 30
  levels deep, such as a long linked list, and a dimension of string type. This is so in earlier releases too. A fix is
  planned for 2.11.
- A calibration with the target `error`, `aserror` or `all` treats uncertainties as if they were values. See "Calibrations
  and time offsets applied by the server" above.
- The fat client loses about 40 kB of memory on each get, and about twice that on a get that fails, so a long session keeps
  growing. This is so in 2.10.0 too. Restart it from time to time, or read through a server.
- The fat client does not return the metadata that the property `get_meta` asks for. On Linux, with the property set, each
  get also loses about 100 kB more memory, so a long session keeps growing. This is so in 2.10.0 too. Leave the property
  off, as it is by default, or request the metadata through a server.
- Structured data requested through another UDA server (`UDA::get()`) fails with an error ("Unknown package Type control
  option") when the inner server, which has the data, is 2.7.0 or later, this release included. Request the data
  directly from that server. Plain data is not affected. When the outer server is 2.10.0, the next request on the
  connection can fail too: upgrading the outer server to 2.10.1 avoids that.
- When structured data does pass through another server, as with an inner server of 2.6.1, the outer server
  leaves a temporary file, `idamXDR` and six characters, in `UDA_WORK_DIR` or `/tmp` for each request. This is so in earlier
  releases and in this one. Remove old ones from time to time.

## 2.10.0 (2026-12-23)

### Upgrading to 2.10

These changes take effect as soon as a site upgrades from 2.9.x. For API and ABI details, see
[docs/api_changes.md](docs/api_changes.md).

**Rebuild everything that links UDA.**
- The libraries now carry ABI version 2.10 (`libuda_client.so.2.10`, `libuda_client.2.10.dylib`,
  `uda_client-2.10.dll`). Rebuild native programs, wrappers and plugins against 2.10.
- On Linux and macOS the server refuses a plugin built for 2.9.x. Windows does not check, so rebuilding
  is the only protection there.
- Old plugin source builds with `uda_plugin()` only with `LEGACY_API`, plus `LINK_CLIENT` if it uses the
  client API. pkg-config `uda-plugins` builds it unchanged.
- A plugin that names its own libraries must link `-luda_plugins_legacy` before `-luda_client`. With
  `-luda_plugins -luda_client`, the deprecated error and log functions bind to the client library's
  copies, and on macOS the client then sees "no error details" and nothing is logged.

**Plugin registry (`udaPlugins.conf`).**
- The sixth field of an entry (index 5, counting from 0) is the plugin's interface version, and the
  server now enforces it. A plugin registered as 1 gets no claims, and its `UDA_PLUGIN_LOG` calls do
  nothing.
- `BYTES`, `HELP` and `UDA` are version 2 in 2.10. A `udaPlugins.conf` kept from 2.9.3 registers them as
  1, so they lose their logging and claims: take their entries from the 2.10 configuration.
- The packages install the test plugins (`TESTPLUGIN`, `LEGACYTEST`, `TEMPLATEPLUGIN`) but register them
  only in `udaPlugins.test.conf`. To opt in for basic functionality tests, run
  `install_plugin install TESTPLUGIN`, or point `UDA_PLUGIN_CONFIG` at `udaPlugins.test.conf`.
- An edited `udaPlugins.conf` is kept through an upgrade, with its old registrations. The new one is
  installed beside it as `udaPlugins.conf.rpmnew` (RPM) or `udaPlugins.conf.dpkg-dist` (DEB): merge it. On a
  site with its own plugins, add the test plugins with `install_plugin install TESTPLUGIN` rather than
  pointing `UDA_PLUGIN_CONFIG` at `udaPlugins.test.conf`, which lists only the bundled plugins.
- `install_plugin install NAME` and `uninstall NAME` now add or remove only that plugin's lines, copied
  unchanged from its `udaPlugins_NAME.conf`, and leave every other line and comment of `udaPlugins.conf` as
  it was. The 2.9.3 script rewrote every entry with fields 6 to 8 set to `1, 1, 1` (interface version 1,
  cacheable, public) and dropped the comments: if a registry was ever edited with it, check the interface
  version, cache permission and public use of each entry (`BYTES`, `HELP` and `UDA` are interface version 2).
  `uninstall` also removes the alias entries the plugin's file added, unless they were edited.
- A request to a registered plugin whose library could not be loaded fails with 999 ("Plugin NAME is
  registered but could not be loaded …; see server log"; for a library built against another UDA version,
  a message telling you to rebuild it), where 2.9.3 returned empty data and no error.
- `UDA_PLUGIN_FAIL_ON_LOAD` is read as a boolean: 0/false/no/off turn it off, and unset or empty leaves
  it off. 2.9.3 turned it on for any value, including `0`.
- A plugin called with interface version 1 that uses plugin logging or claims gets one warning in the server log
  per plugin per server process. Register it as version 2 in the sixth field, rebuilding it with
  `INTERFACE_VERSION 2` first if it was built for version 1. The library's own logging on a plugin's behalf can
  also raise the warning.

**Session abort.**
- When a 2.10 client cancels a request, its server process exits at once with status 151. Custom
  systemd units need `SuccessExitStatus=0 151`; the installed `uda@.service` has it.
- `UDA_SERVER_SESSION_ABORT=0` turns it off. A value that is not a boolean also turns it off, with a
  warning. An empty value counts as unset, so abort stays on.
- A cancel that returns 1 while a get is waiting for its reply now always ends that get with
  `UDA_REQUEST_CANCELLED` (`CancelledException` in pyuda). Before, a cancel arriving as a get began could return 1
  and the get still complete. A cancel that lands after the reply has been read, as the get returns, can still
  return 1 while the get returns its data; the next get opens a new connection.

**TLS and authentication.**
- Clients verify the server's hostname on mutual-TLS connections too. A client that connects by an alias
  or an IP address not in the server certificate fails after the upgrade. Only
  `UDA_CLIENT_TLS_VERIFY_HOSTNAME=0` (or `false`, `no`, `off`) turns the check off.
- `-DSSLAUTHENTICATION=ON` now means TLS plus OIDC (libcurl, jwt-cpp and toml++). For TLS only, build
  with `-DENABLE_TLS=ON`.
- A misspelt `UDA_SERVER_TLS_MODE` or `UDA_CLIENT_TLS_MODE`, or `UDA_SERVER_AUTHENTICATION` on a server
  built without OIDC, refuses every connection.
- A server whose `UDA_SERVER_SSL_AUTHENTICATE` (the older switch, read only when `UDA_SERVER_TLS_MODE` is not
  set) holds text that is not a boolean now refuses every connection, as a misspelt `UDA_SERVER_TLS_MODE`
  does, with a message in the server log. 2.9.3 and the earlier 2.10 builds read it as off and served in the
  clear. `1`, `true`, `yes`, `on` (any case) still mean TLS on, `0`, `false`, `no`, `off` still mean off, and
  unset or empty is still off. What changes: `y`, `n`, `t`, `enable`, `disable`, `01`, `2` and a value with a
  space round it. The client's `UDA_CLIENT_SSL_AUTHENTICATE` is unchanged.
- The client sends its token once per connection, in the handshake. The server never keeps a token or
  passes it to plugins.
- A refused client is told a fixed sentence ending `[reason=<REASON_CODE>]`. The detail is only in the
  server's `refused_requests.log`.
- While `UDA_AUTH_TOKEN` is set, the client does not use its file cache. An empty `UDA_AUTH_TOKEN` counts
  as unset: no token is sent and the cache stays in use.
- After a 706 (token expired) the client closes the connection, and the next request reconnects with the
  token `UDA_AUTH_TOKEN` then holds.
- An identity provider on a private CA: instead of installing the CA system-wide, you can name it with
  `UDA_SERVER_OIDC_CA_BUNDLE` (or `ca_bundle` per provider, which wins). It replaces the system trust store
  for that provider's fetches. A missing or unreadable file does not stop the server starting: every bearer
  token is refused with 701, and the path appears only in the server log. Check that a token is accepted
  after setting it. Use an absolute path that untrusted users cannot write to.
- Claim policy (`UDA_SERVER_OIDC_REQUIRED_CLAIMS`, `required_claims`): a value with no rules, such as `;` or
  blanks, counts as not set. A provider needs an audience (with audience verification on), a legacy Keycloak
  client id or at least one rule; otherwise the configuration is refused (701). `path:exists:value`, and a rule
  ending in `:`, are refused when the configuration is loaded (701). Rules replace the legacy
  `azp == client id` check: add `azp:equals:<client id>` to keep it. See
  [docs/authentication.md](docs/authentication.md).

**Landlock (source builds with `ENABLE_LANDLOCK=ON` only).**
- Experimental in 2.10. It fails closed: on a kernel without Landlock enabled or with Landlock ABI below 3
  every connection is dropped, and a `udaserver.cfg` kept from 2.9.3 grants no paths. Start from the 2.10
  `udaserver.cfg`.
- An unrecognised `UDA_LANDLOCK` value drops every connection. In builds without Landlock (the packages),
  a non-empty `UDA_LANDLOCK_*_PATHS` list, or `UDA_LANDLOCK` on, requests a policy, which such a build
  refuses, dropping every connection; `UDA_LANDLOCK=off` overrides the path lists. An empty variable
  counts as unset.
- With an OIDC CA bundle set, list that file in `UDA_LANDLOCK_READONLY_PATHS`. A missing entry is not
  caught when the configuration is loaded; the identity-provider fetches fail instead (702 or 703).

**Data values and shapes.**
- Dimension values from plugin-supplied models (methods 0, 1 and 3) are decoded with corrected
  arithmetic, so a float axis can change in its last bits.
- A regular axis from a 2.9.x server is rebuilt by a 2.10 client as start + i × step; a 2.9.x client
  adds the step repeatedly. On long `float` axes the two can disagree by many steps (measured: up to about
  100 steps at 100,000 points, about 9,500 at 1,000,000; about 1e-5 of a step on `double` axes). The 2.10
  values were closer to the original data in every measured case.
- A malformed dimension model fails the request with error 44 or 45 instead of returning bad data.
- If you upgrade the server first, 2.9.x clients see the data changes too: compressed axes reach them
  exactly or uncompressed (some transfers are larger), and the server-side subsetting, `get_scalar` and
  44/45 changes apply to them.
- `get_scalar` reduces a rank-1 result only when its axis is all zero. An axis that varies (0, 1, 2, …)
  is kept.
- Subsets: `[0:10:3]` returns four values with a four-point dimension (2.9.3 gave a three-point
  dimension); rank-2 subsets along dimension 0 return correct values; a zero stride or an out-of-range start is an error;
  an out-of-range end is clamped; a malformed subset fails the request. The subsetting code now handles value
  subsets (compared in double precision, with `!=` dropping exact matches and `!~=` the nearest value), but no
  request syntax reaches it yet: bracket subsets take indices only, and the server-side `SUBSET` function and
  XML subset actions refuse a value operation with an error, so a value subset is still an error to a client.
- A bracket subset component `*` selects the whole of its dimension, as `[:]` does: `[*]`, `[*,3]` and `[2:5,*]`.
  In earlier 2.10 release candidates `[*]` returned only the first element (no error); 2.9.3 failed the request.
  A 2.9.3 server still fails it, so a new client talking to a 2.9.3 server gets that failure; a 2.9.3 client
  talking to a 2.10 server gets the whole dimension.
- When a signal has separate upper and lower errors, a subset returns the lower errors of the selected
  elements. Before, they were returned unsubset, so a client got the lower errors of the first elements, not
  of the ones it asked for (and the server could fail when only the dimension had lower errors).
- `UDA_DOWNLOADABLE_PATHS` matches whole path components: `/data` no longer allows `/data2`.
- A bound or stride beyond the `int` range in a slice is saturated, not truncated: `[0:10:4294967297]` selects
  one element, where 2.9.3 truncated the stride to 1 and returned the whole range. A stride at least as long
  as the range selects one element (the first, or the last for a negative stride): `[0:10:100]` returns `[0]`
  with a one-point dimension (2.9.3 returned the value with an empty dimension).
- A 2.9.3 server compresses a descending `unsigned int` or `unsigned long` dimension of four or more points
  (for example `10, 9, 8, 7, 6`) with a step that has wrapped round. A 2.10 client checks the model and fails
  the request with error 44 (`UNCOMPRESS_INVALID_MODEL`). Upgrade the server: a 2.10 server compresses these
  dimensions exactly. See [docs/protocol/protocol-11.md](docs/protocol/protocol-11.md).

**pyuda.**
- `cancellable=True`: the native free of a result is deferred until the request has returned, raised or been
  cancelled. While it is in flight, other threads may only release references, use numpy arrays they already
  hold and call `Client.cancel()`; anything else, including reading an earlier result or anything obtained from
  one, starting another request, `close_connection()`, `reset_connection()` or setting a client property, is
  unsupported (PyUDA raises `ClientException` when it detects such a read, but does not guarantee to). The
  handle-reuse client properties and free-threaded Python builds are not supported at all. See
  [docs/wrappers/python.md](docs/wrappers/python.md).
- After a parent process has used the connection, any call in a forked child raises
  `pyuda.ClientException`. Make the first request in the workers, or use the `spawn` or `forkserver`
  start methods.
- `get_property('altrank')` returns an `int`, and `altdata` is a boolean flag.
- `Client.test_connection()` makes its request from a separate Python interpreter;
  `test_tcp_connection()` is a TCP-only check.

**Limits and robustness.**
- A subset's bounds and stride are checked before it is applied (see the subset entries above).
- An operation of the server-side `SUBSET` function, or of an XML subset action, that is not a supported form or is
  not a whole number that fits is refused with an error reply, and the connection goes on serving requests.
- Request text that does not fit the fixed field it is copied to is refused with an error, not written past the end of
  the field, and nothing is truncated. This covers a bracket subset with more components than the maximum rank
  (`UDA_MAX_DATA_RANK`) or with text longer than its field; an XML subset action with more operations than that; the
  function name, the substituted source, and on the server-side `SUBSET` function and in XML subset, composite,
  documentation and calibration actions every name, signal, member, function, file, format, label, unit and
  description value (1023 characters is the longest that fits). An over-long function name or SUBSET/XML value is
  error 18000 (`SIGNAL_ARG_TOO_LONG`) and an over-long substituted source 18001 (`SOURCE_ARG_TOO_LONG`).
- The client refuses a server reply whose error stack holds more than 30 records (`UDA_MAX_ERRORS`): the
  decode fails. A conforming server never sends more.
- `idamClientAPI()` and `idamClientFileAPI()` refuse a source argument that does not fit the request (for the
  latter, `format::` plus the file name) before connecting. They return `-18001` (`SOURCE_ARG_TOO_LONG`)
  with an error recorded. (2.9.3 truncated the file name silently when `idamClientFileAPI()` was given a
  format.)
- If a plugin fails after setting the rank of its result but before allocating the dimensions, the server
  reports the plugin's error to the client.
- Server-side expansion of `$NAME` in a request path (the `BYTES` plugin's `path` argument, and file-format
  requests such as `$MAST_DATA/30420/my_data.nc`) still takes the variable from the server's environment, and
  gives the same path as before for every path that gave a usable one before, including `$NAME/x` and
  `/mnt/$NAME/x` with an absolute value, and `/mnt$NAME/x`. A path that does not fit in 1023 characters once
  expanded is refused with error 18001 (`SOURCE_ARG_TOO_LONG`). Where the result differs from 2.9.3,
  2.9.3 gave a different path:
  - a variable that is not set, and a `$` with no name (`$`, `$/x`), are left in the path as written (2.9.3
    dropped the `$`); a variable that is set but empty is expanded (`/mnt/$EMPTY/x` gives `/mnt//x`);
  - every variable in the path expands, and a variable may stand at the end of a path (2.9.3 did not expand
    these);
  - after other text, a relative or empty value is joined as written (`/mnt/$REL/x` gives `/mnt/relative/dir/x`;
    2.9.3 kept the variable's name in the path).
- A `BYTES` `path` argument of 1024 characters or more is refused with error 18001 (2.9.3 cut it to 1023
  characters, so the file was reported as not found). The stock client can send a path of that length.
- A string field of a request or reply (a path, a signal name, an error message) that arrives with as many
  characters as the array it is stored in (1024 for most) is now refused by the receiver, which used to accept
  it. A UDA client or server never sends one: a field holds at most one character fewer than its size, for the
  terminator. Character arrays inside structures sent as structured data are not affected: one that fills its
  array with no terminator is transferred as before. A longer string is refused or, for a two dimensional
  array, cut to the row.
- Received structured data is validated more strictly: counts, ranks and sizes are checked before they are used, the
  definition of a received structure must be consistent (every field lies within the structure), and a message that
  fails these checks is refused. A client or server that sends well-formed structured data is not affected.
- A path refused by `BYTES` (outside `UDA_DOWNLOADABLE_PATHS`) is reported to the client as the client wrote it
  (`Bad Path Provided $MAST_DATA/…`), not as expanded on the server; the server log still has the expanded
  path. An external user is refused before the path is looked at.
- When plugin output goes to a temporary file (`idamPLUGINXXXXXX` in `UDA_PLUGIN_REDIRECT_DIR`, default `/tmp`;
  not when `UDA_PLUGIN_REDIRECT_FILE` is set), the name is removed as soon as the file is open on Linux and
  macOS, so a session ended by a client cancel (status 151) leaves nothing behind. Files left by earlier
  versions can be deleted when no older server is running.
- `refused_requests.log` and `auth.log` are opened close-on-exec, so processes the server starts do not
  inherit them.

**Deprecations.**
- `wrap_string()` in the installed header `clientserver/xdrlib.h` is deprecated and will be removed at the
  next ABI break (3.0). It has no caller in UDA and no stated buffer size. Use `WrapXDRString()` or
  `WrapXDRFixedString()`, which take the limit. The function itself is unchanged.

**Logs.**
- Timestamps are UTC with six-digit microseconds. Server log files are opened in append mode
  (`UDA_LOG_MODE=w` restores truncation). `refused_requests.log` is always created. Check log parsers and
  rotation.

**Building.**
- The C++ wrapper headers need C++17. The `uda-cpp` and `uda-fat-cpp` pkg-config modules add no `-std`
  flag, so on a compiler that defaults to C++14 (GCC 8 on Rocky or RHEL 8) add
  `-std=c++$(pkg-config --variable=cxx_std uda-cpp)`. The standalone C++ wrapper's CMake package sets it.
- pkg-config: the plain modules no longer add libxml2's flags, `Requires: fmt`, `-luda_serialisation` or
  the memcached libraries, as 2.9.3's did; `Requires` is `libtirpc` only, where needed. The libraries needed
  only for static linking (OpenSSL, fmt, libxml2) are in `Libs.private`, with the `-L` directories they were
  found in (so static linking finds Homebrew's OpenSSL on macOS): static consumers must
  add `--static`. If you took the libxml2 include path or fmt from `uda-client`, use their own modules.
  Cap'n Proto builds have a `uda-serialisation` module for the serialisation API, and no longer give every
  `uda-client` consumer Cap'n Proto's flags (2.9.3's `Requires: capnp`): if your code uses Cap'n Proto
  headers itself, ask for `capnp` directly. memcached, client2 and server2 are not built in 2.10. When
  shared libraries are built, `-shared` variants (`uda-client-shared` and so on) list only the shared libraries.
- Installed headers: `server/pluginInterface.h` (host functions, `extern "C"`) is new; `udaGetData()` takes
  an opaque `const AUTH_PAYLOAD*`, so no installed header needs nlohmann/json.
- The Java wrapper is no longer built by default.
- memcached support and the experimental client2/server2 are disabled in 2.10: `-DNO_MEMCACHE=OFF` and
  `-DENABLE_SERVER2=ON` fail at configure, client2 is not built or installed, and defining `UDA_CLIENT2`
  before including `uda.h` is an `#error`. A site that used a memcached cache gets no cache. The client
  file cache (`FILE_CACHE`) is write-only: leave it unset.
- CMake 3.14 or newer is required; the unit tests need 3.16 and the `.deb` needs 3.20.
  `-DUDA_BUILD_TESTS=OFF` (default `ON`) skips the tests, so a server build then needs only 3.14 and does
  not download Catch2.


### Known issues in 2.10.0

- **The TLS server has no handshake timeout** (fixed in 2.10.1, for plain TCP as well). A peer that connects and sends nothing, or stalls mid-handshake,
  holds that connection's server process for as long as it keeps the connection open; 2.9.3 is the same. Peers
  from a few addresses can use up the 100 connections allowed as packaged (30 per address). Restrict the TLS port
  by firewall and keep the packaged limits. A server process that has logged no request for a long time may be
  such a connection; killing it frees its slot (and ends the session if it was a real client). Plain-TCP servers
  drop a silent peer after 10 minutes, but a peer that sends slowly, or asks for a long timeout, can hold a
  process in the same way.
- **GitHub's source archive of 2.10.0 builds as version 2.9.3.106.** The code is that of 2.10.0, and so are the library
  file names, the ABI version and the protocol. Clones of the repository, the release's packages and the PyPI wheels are
  not affected. In a build from the archive:
  - `getUdaBuildVersion()`, the server's `HELP` plugin, `version.h`, the environment module and `pyuda.__version__` report
    2.9.3.106 (pip lists `2.9.3.post106.dev…`);
  - `find_package(UDA 2.10)`, `pkg-config --atleast-version=2.10 uda-client` and `pyuda>=2.10` are not satisfied;
  - a `.deb` built from it has version 2.9.3 and an `.rpm` 2.9.3.106, so package managers take it for older than 2.10.0.

  Build 2.10.0 from a clone, or change the `GIT_ARCHIVE_DESCRIBE` line of the archive's `CMakeLists.txt` to
  `set( GIT_ARCHIVE_DESCRIBE [[2.10.0]] )` before configuring.

## Earlier releases

See the "Notable release history" table in [docs/api_changes.md](docs/api_changes.md).
