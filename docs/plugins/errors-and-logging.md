---
layout: default
title: Errors, logging and calling other plugins
parent: Creating a UDA plugin
nav_order: 4
---

# Errors, logging and calling other plugins

```cpp
UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, 1234, "Unable to open file");   // record, log, return 1234
UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Something failed");                  // code 999
UDA_PLUGIN_RAISE_ERROR_F(plugin_interface, "Bad value: %d", value);            // formatted, code 999

UDA_PLUGIN_ADD_ERROR(plugin_interface, code, "message");                       // record only, no return
UDA_PLUGIN_ADD_SYS_ERROR(plugin_interface, errno, "");                         // appends strerror(errno)

UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "Reading %s\n", path);         // to the server's log
```


## Reporting errors

The server collects `plugin_interface->error_stack` after each call and sends it to the client. Record errors with
the macros above, which write to that stack, and return the error code (the `RAISE` forms do both).
Do not use `addIdamError()` or `concatUdaError()` in new code: they record into library-global state that the server
may never read.

Records keep their insertion order (at most `UDA_MAX_ERRORS`, 30). The first is the root cause and gives the error
code and message the client sees: in the [first plugin]({{ '/plugins/run-and-call/' | relative_url }}) the plugin raised 1003 and
the C client's `getIdamErrorCode()` returned 1003. A plugin that returns non-zero without recording anything still
fails the request, with the returned code and a generic message. The error's location is the C++ function that raised
it (`[demoPlugin]` in the example).

## Logging

Log through the interface, never to stdout or stderr (which may be the client connection under xinetd).
Messages go to the server's configured log at its configured level (`UDA_LOG_LEVEL` in `udaserver.cfg`), in the
server's own layout (time, source file and line) with the plugin's name. The debug line of the
[first plugin]({{ '/plugins/quickstart/' | relative_url }}), at `UDA_LOG_LEVEL=DEBUG`, was written to `DebugServer.log` as:

```
2026:12:17T22:43:47.925323Z, demo.cpp:17 >> [DEMO] DEMO::add called
```

The level is tested before the message is formatted, so disabled debug logging is cheap. Logging needs interface
version 2: under a plugin registered for version 1, `UDA_PLUGIN_LOG` does nothing
([Registering a plugin]({{ '/plugins/registration/' | relative_url }})).

## Shared helpers

Helpers that can fail or trace take a diagnostics context. Pass `udaPluginDiagnostics(plugin_interface)`, which
records their errors on the interface and sends their traces to the server's log:

```c
UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
err = udaExpandEnvironmentVariablesBounded(&diag, path, sizeof(path)); // non-zero: does not fit, path unchanged
err = udaMakeRequestData(&diag, &request, *plugin_interface->pluginList, plugin_interface->environment);
udaPrintDataBlock(&diag, *plugin_interface->data_block);
```

The context points into `plugin_interface`: use it only during the current call. Helpers that cannot fail (data
block initialisation, string utilities, user defined type registration) are unchanged.

## Calling other plugins

```cpp
int err = udaCallPlugin(plugin_interface, "DEMO::add(a=20,b=22)");
if (err != 0) {
    UDA_PLUGIN_ADD_ERROR(plugin_interface, err, "nested call failed");   // context after the child's records
    return err;
}
// the child's result is now in plugin_interface->data_block
```

`CALL_PLUGIN(plugin_interface, "FMT", args...)` does the same with a formatted request and adds that context itself.
The child runs with an empty error stack and the parent's logging, and its records are appended to the parent's before
any context the parent adds. Run through the server with `DEMO::add(a=20)` as the child, the client saw
`[demoPlugin]: Required argument 'b' not given` first and the parent's `nested call failed` after it.

* A child failure is returned before any subsetting in the request (such as `[0:10]`) is applied.
* A child called with arguments sees only its own name-value pairs and does not overwrite the caller's. A child called
  with none (`"PLUGIN::fn()"`) inherits a private copy of the caller's pairs. A child that keeps a pair's string
  beyond the call must copy it.
* With `UDA_PLUGIN_LAZY_LOAD=1`, `udaCallPlugin()` loads the child if needed. A plugin that calls another plugin's
  entry function itself must call `udaEnsurePluginLoaded()` (`server/pluginLoader.h`) first.
* An interface a plugin builds itself and passes to `callPlugin` or `udaDispatchPlugin` must be a copy of the one it
  was given, or zero-initialised.

## Plugins that are also clients

A plugin that makes its own UDA client request (link with `LINK_CLIENT`, see
[uda_plugin() and linking]({{ '/plugins/cmake-reference/' | relative_url }})) must still report through its interface: errors
recorded through the client library go to the client's error stack, which the server never reads. Read the downstream
failure with `getUdaServerErrorStack()` and append the relevant records with `udaAppendErrorStack()`.
