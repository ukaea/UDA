########################################################################################################################
# A plugin whose library writes to stdout and stderr when it is loaded (from a constructor), as a library with a chatty
# dependency or initialiser does. Used to test that loading a plugin at its first use (UDA_PLUGIN_LAZY_LOAD) keeps that
# output off the protocol stream: on a server run from xinetd, stdout is the client's socket.
#
# NOT installed and NOT in the default registry (NO_INSTALL): a server that loads it at start (the default, eager mode)
# writes that output before any capture is in place: if the server binary is started directly with the connection on
# stdout (inetd style; the shipped udaserver.sh sends stdout to a log file) that is the client's socket, and breaks it. Only the lazy
# system test registers it (test/lazy/run_lazy_ctor_test.sh, run as the LazyCtorOutput test).

include( plugins )

uda_plugin(
  NAME CTORTEST
  NO_INSTALL
  INTERFACE_VERSION 2
  ENTRY_FUNC ctorTestPlugin
  DESCRIPTION "Test plugin whose library writes to stdout and stderr when loaded"
  EXAMPLE "CTORTEST::get()"
  LIBNAME ctortest_plugin
  SOURCES ctortest_plugin.cpp
)
