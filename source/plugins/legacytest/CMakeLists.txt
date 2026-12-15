########################################################################################################################
# A plugin written against the deprecated plugin API (addIdamError(), UDA_LOG, RAISE_PLUGIN_ERROR, ...), to test that
# libuda_plugins_legacy delivers its errors and log messages to the server. Removed with that library in 3.0.

if( NOT UDA_LEGACY_PLUGIN_API )
  return()
endif()

find_package( LibXml2 REQUIRED )

if( WIN32 OR MINGW )
  find_package( XDR REQUIRED )
else()
  find_package( TIRPC QUIET )
endif()

include( plugins )

uda_plugin(
  LEGACY_API
  TEST_PLUGIN
  NAME LEGACYTEST
  ENTRY_FUNC legacyTestPlugin
  DESCRIPTION "Test plugin for the deprecated plugin API"
  EXAMPLE "LEGACYTEST::raise()"
  LIBNAME legacytest_plugin
  SOURCES legacytest_plugin.cpp
  EXTRA_LINK_LIBS
    LibXml2::LibXml2
)
