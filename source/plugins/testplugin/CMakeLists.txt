########################################################################################################################
# Dependencies

find_package( LibXml2 QUIET )
find_package( fmt REQUIRED )

if( NOT LIBXML2_FOUND )
  message( WARNING "Libxml2 not found - skipping test plugin" )
  return()
endif()

if( WIN32 OR MINGW )
  find_package( XDR REQUIRED )
else()
  find_package( TIRPC QUIET )
endif()

set( TESTPLUGIN_AUTHZ_SOURCES )
set( TESTPLUGIN_AUTHZ_LINK_LIBS )
if( ENABLE_OIDC_AUTH )
  find_package( CURL REQUIRED )
  # TESTPLUGIN::authorise() calls out over HTTP. It compiles the shared http_client translation unit directly
  # rather than linking the server auth objects, because plugins link the UDA client library, which is
  # deliberately free of any libcurl dependency. http_client.cpp parses JSON; nlohmann may be a FetchContent
  # target with no system include path.
  set( TESTPLUGIN_AUTHZ_SOURCES testplugin_authz.cpp ${CMAKE_SOURCE_DIR}/source/authentication/http_client.cpp )
  set( TESTPLUGIN_AUTHZ_LINK_LIBS CURL::libcurl nlohmann_json::nlohmann_json )
endif()

include( plugins )

uda_plugin(
  TEST_PLUGIN
  NAME TESTPLUGIN
  ENTRY_FUNC testplugin
  DESCRIPTION "Generate Test Data"
  EXAMPLE "TESTPLUGIN::test1()"
  LIBNAME testplugin_plugin
  INTERFACE_VERSION 2
  SOURCES testplugin.cpp teststructs.cpp ${TESTPLUGIN_AUTHZ_SOURCES}
  EXTRA_LINK_LIBS
    LibXml2::LibXml2
    fmt::fmt
    ${TESTPLUGIN_AUTHZ_LINK_LIBS}
)
