########################################################################################################################
# Dependencies

find_package( LibXml2 QUIET )

if( NOT LIBXML2_FOUND )
  message( WARNING "Libxml2 not found - skipping template plugin" )
  return()
endif()

include( plugins )

uda_plugin(
  TEST_PLUGIN
  NAME TEMPLATEPLUGIN
  INTERFACE_VERSION 2
  ENTRY_FUNC templatePlugin
  DESCRIPTION "Standardised Plugin Template"
  EXAMPLE "TEMPLATEPLUGIN::functionName()"
  LIBNAME template_plugin
  SOURCES templatePlugin.cpp
  EXTRA_LINK_LIBS
    LibXml2::LibXml2
)
