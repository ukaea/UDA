cmake_minimum_required( VERSION 3.12 )
project( uda_plugin_consumer LANGUAGES CXX )

# Builds out-of-tree plugins against an installed UDA package, as a plugin author would:
#   - a plugin that needs only the plugin support library (the default),
#   - a plugin that uses the client API (LINK_CLIENT),
#   - a plugin still written against the deprecated plugin API (LEGACY_API), when the package provides it.
find_package( UDA CONFIG REQUIRED COMPONENTS Plugin )
if( TARGET UDA::client_static )
  message( FATAL_ERROR "The plugin SDK imported the static client" )
endif()

uda_plugin(
  NAME CONSUMER
  EXTRA_NAMES CONSUMER_ALIAS
  LIBNAME consumer_plugin
  ENTRY_FUNC consumerPlugin
  DESCRIPTION "Installed plugin SDK smoke test"
  EXAMPLE "CONSUMER::value()"
  SOURCES plugin.cpp
)

uda_plugin(
  LINK_CLIENT
  NAME CONSUMERCLIENT
  LIBNAME consumer_client_plugin
  ENTRY_FUNC consumerClientPlugin
  DESCRIPTION "Installed plugin SDK smoke test, using the client API"
  EXAMPLE "CONSUMERCLIENT::value()"
  SOURCES plugin_client.cpp
)

if( TARGET UDA::plugins_legacy )
  uda_plugin(
    LEGACY_API
    NAME CONSUMERLEGACY
    LIBNAME consumer_legacy_plugin
    ENTRY_FUNC consumerLegacyPlugin
    DESCRIPTION "Installed plugin SDK smoke test, using the deprecated plugin API"
    EXAMPLE "CONSUMERLEGACY::value()"
    SOURCES plugin_legacy.cpp
  )
endif()

# The stateless plugin must not pull in the client library
get_target_property( _consumer_libs consumer_plugin LINK_LIBRARIES )
get_target_property( _sdk_libs UDA::plugins INTERFACE_LINK_LIBRARIES )
foreach( _lib IN LISTS _consumer_libs _sdk_libs )
  if( _lib MATCHES "client" )
    message( FATAL_ERROR "The stateless plugin links the client library: ${_lib}" )
  endif()
endforeach()

# Each plugin must load and export its entry function (UDA_PLUGIN_API), as the server needs
if( NOT WIN32 )
  enable_testing()
  add_executable( load_plugin load_plugin.cpp )
  target_link_libraries( load_plugin PRIVATE ${CMAKE_DL_LIBS} )
  # Like the server, the loader supplies the run path that finds the libraries the plugins depend on
  set_target_properties( load_plugin PROPERTIES BUILD_RPATH
    "$<TARGET_FILE_DIR:UDA::plugins>;$<TARGET_FILE_DIR:UDA::client_shared>" )
  add_test( NAME load_consumer_plugin COMMAND load_plugin $<TARGET_FILE:consumer_plugin> consumerPlugin )
  add_test( NAME load_consumer_client_plugin
    COMMAND load_plugin $<TARGET_FILE:consumer_client_plugin> consumerClientPlugin )
  if( TARGET UDA::plugins_legacy )
    add_test( NAME load_consumer_legacy_plugin
      COMMAND load_plugin $<TARGET_FILE:consumer_legacy_plugin> consumerLegacyPlugin )
  endif()
endif()

# ELF platforms resolve the plugins' dependencies through the library path, so supply the SDK's directories
if( NOT WIN32 AND NOT APPLE )
  set( _sdk_path "$<TARGET_FILE_DIR:UDA::plugins>:$<TARGET_FILE_DIR:UDA::client_shared>" )
  set_tests_properties( load_consumer_plugin load_consumer_client_plugin PROPERTIES
    ENVIRONMENT "LD_LIBRARY_PATH=${_sdk_path}" )
  if( TARGET UDA::plugins_legacy )
    set_tests_properties( load_consumer_legacy_plugin PROPERTIES ENVIRONMENT "LD_LIBRARY_PATH=${_sdk_path}" )
  endif()
endif()
