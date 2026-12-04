########################################################################################################################
# Dependencies

find_package( LibXml2 QUIET )
find_package( fmt REQUIRED )

if( ENABLE_OIDC_AUTH )
  find_package( CURL REQUIRED )
  # http_client.cpp parses JSON responses; nlohmann may be a FetchContent target with no system include path.
  set( HELP_AUTHZ_LINK_LIBS CURL::libcurl nlohmann_json::nlohmann_json )
  # HELP::authorise() calls out over HTTP. It compiles the shared http_client translation
  # unit directly rather than linking the server auth objects, because plugins link the
  # UDA client library, which is deliberately free of any libcurl dependency.
  set( HELP_AUTHZ_SOURCES ${CMAKE_SOURCE_DIR}/source/authentication/http_client.cpp )
endif()

if( NOT LIBXML2_FOUND )
  message( WARNING "Libxml2 not found - skipping help plugin" )
  return()
endif()

if( WIN32 OR MINGW )
  find_package( XDR REQUIRED )
else()
  find_package( TIRPC QUIET )
endif()

include( plugins )

uda_plugin(
  NAME HELP
  INTERFACE_VERSION 2
  ENTRY_FUNC helpPlugin
  DESCRIPTION "Service Discovery: list the details on all registered services"
  EXAMPLE "HELP::services()"
  LIBNAME help_plugin
  SOURCES help_plugin.cpp ${HELP_AUTHZ_SOURCES}
  EXTRA_LINK_LIBS
    LibXml2::LibXml2
    fmt::fmt
    nlohmann_json::nlohmann_json   # HELP::authorise() builds and parses JSON
    ${HELP_AUTHZ_LINK_LIBS}
)
