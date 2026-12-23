########################################################################################################################
# Dependencies

find_package( LibXml2 REQUIRED )
find_package( OpenSSL REQUIRED )
find_package( fmt REQUIRED )
find_package( Boost REQUIRED )

if( WIN32 OR MINGW )
  find_package( XDR REQUIRED )
  find_package( dlfcn-win32 CONFIG REQUIRED )
else()
  find_package( TIRPC QUIET )
endif()

########################################################################################################################
# Sources

set( SRC_FILES
  applyXML.cpp
  closeServerSockets.cpp
  createPluginInterface.cpp
  createXDRStream.cpp
  getPluginAddress.cpp
  getServerEnvironment.cpp
  handshake_deadline.cpp
  initPluginList.cpp
  landlock_config.cpp
  makeServerRequestBlock.cpp
  pluginInterface.cpp
  pluginStreamRedirect.cpp
  serverGetData.cpp
  serverLegacyPlugin.cpp
  serverPlugin.cpp
  serverProcessing.cpp
  serverAdopt.cpp
  serverParseServerSide.cpp
  serverStartup.cpp
  writer.cpp
)

set( HEADER_FILES
  applyXML.h
  closeServerSockets.h
  createXDRStream.h
  getPluginAddress.h
  pluginLoader.h
  getServerEnvironment.h
  handshake_deadline.h
  initPluginList.h
  landlock.h
  makeServerRequestBlock.h
  pluginInterface.h
  serverGetData.h
  serverLegacyPlugin.h
  serverPlugin.h
  serverProcessing.h
  serverParseServerSide.h
  serverStartup.h
  serverSubsetData.h
  sleepServer.h
  udaLegacyServer.h
  udaServer.h
  writer.h
)

########################################################################################################################
# Targets

# Server-support: code shared by the server and the plugin support library (libuda_plugins), which uses it for
# nested callPlugin() subsetting. It must depend only on clientserver/structures/logging, never on the server.
add_library( server-support-objects OBJECT serverSubsetData.cpp serverSubsetData.h pluginLoader.cpp pluginLoader.h )

# The same, built for the plugin support library: no legacy global-state entry points (UDA_COMMON_BUILD)
add_library( server-support-common-objects OBJECT serverSubsetData.cpp serverSubsetData.h pluginLoader.cpp pluginLoader.h )
target_compile_definitions( server-support-common-objects PRIVATE UDA_COMMON_BUILD )

foreach( target server-support-objects server-support-common-objects )
  target_include_directories( ${target} PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_CURRENT_SOURCE_DIR} )
  target_compile_definitions( ${target} PRIVATE SERVERBUILD )
  target_link_libraries( ${target} PRIVATE fmt::fmt Boost::boost LibXml2::LibXml2 )
endforeach()

set( SERVER_AUTH_SRCS )
if( ENABLE_OIDC_AUTH )
  list( APPEND SERVER_AUTH_SRCS handshake_auth.cpp )
endif()

add_library( server-objects OBJECT
  udaServer.cpp
  ${SERVER_AUTH_SRCS}
  udaLegacyServer.cpp
  createXDRStream.cpp
  sleepServer.cpp
  ${SRC_FILES}
  ${HEADER_FILES}
)
target_include_directories( server-objects PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_CURRENT_SOURCE_DIR} )
target_compile_definitions( server-objects PRIVATE SERVERBUILD )
# The verified claims are nlohmann::json (authentication/claims.h) in every build: the
# plugin interface carries them whether or not this server validates tokens.
target_link_libraries( server-objects PRIVATE fmt::fmt Boost::boost OpenSSL::SSL LibXml2::LibXml2
  nlohmann_json::nlohmann_json )
if( ENABLE_OIDC_AUTH )
  # handshake_auth.cpp and udaServer.cpp reach the auth headers, which use jwt-cpp.
  target_link_libraries( server-objects PRIVATE jwt-cpp::jwt-cpp )
endif()

add_library( fatserver-objects OBJECT
  fatServer.cpp
  serverSubsetData.cpp
  pluginLoader.cpp
  ${SRC_FILES}
  ${HEADER_FILES}
)
target_include_directories( fatserver-objects PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_CURRENT_SOURCE_DIR} )
target_compile_definitions( fatserver-objects PRIVATE SERVERBUILD )
target_link_libraries( fatserver-objects PRIVATE fmt::fmt Boost::boost OpenSSL::SSL LibXml2::LibXml2
  nlohmann_json::nlohmann_json )
if( ENABLE_OIDC_AUTH )
  target_link_libraries( fatserver-objects PRIVATE jwt-cpp::jwt-cpp )
endif()

target_compile_definitions( fatserver-objects PRIVATE -DFATCLIENT )

if( ENABLE_LANDLOCK )
  foreach( target server-objects fatserver-objects )
    target_sources( ${target} PRIVATE landlock.cpp )
    target_compile_definitions( ${target} PRIVATE USE_LANDLOCK )
  endforeach()
endif()

set( SERVER_OBJ
  $<TARGET_OBJECTS:server-objects>
  $<TARGET_OBJECTS:server-support-objects>
  $<TARGET_OBJECTS:clientserver-server-objects>
  $<TARGET_OBJECTS:logging-server-objects>
  $<TARGET_OBJECTS:structures-server-objects>
  $<TARGET_OBJECTS:authentication-server-objects>
  $<TARGET_OBJECTS:cache-objects>
)

add_library( server-static STATIC ${SERVER_OBJ} )
if( BUILD_SHARED_LIBS )
  add_library( server-shared SHARED ${SERVER_OBJ} )
endif()

set( LINK_XDR )
set( EXE_FLAG )
if( WIN32 OR MINGW )
  set( EXE_FLAG WIN32 )
  set( LINK_XDR XDR::XDR ws2_32 )
elseif( TIRPC_FOUND )
  set( LINK_XDR TIRPC::TIRPC )
endif()

# The object libraries compile the RPC/XDR code, so they need the same headers and -D__TIRPC__ as the archives.
target_link_libraries( server-objects PRIVATE ${LINK_XDR} )
target_link_libraries( fatserver-objects PRIVATE ${LINK_XDR} )
target_link_libraries( server-support-objects PRIVATE ${LINK_XDR} )
target_link_libraries( server-support-common-objects PRIVATE ${LINK_XDR} )

set( LINK_MEMCACHED )
if( TARGET LibMemcached::LibMemcached )
  set( LINK_MEMCACHED LibMemcached::LibMemcached )
endif()

target_link_libraries( server-static PRIVATE ${LINK_XDR} fmt::fmt )
if( BUILD_SHARED_LIBS )
  target_link_libraries( server-shared PRIVATE ${LINK_XDR} fmt::fmt )
endif()

add_executable( server-exe ${EXE_FLAG} serverMain.cpp )
target_include_directories( server-exe PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_CURRENT_SOURCE_DIR} )
target_compile_definitions( server-exe PRIVATE SERVERBUILD )

########################################################################################################################
# Add libraries

set( CLIENT_STATIC )
if( BUILD_SHARED_LIBS )
  set( CLIENT_STATIC client-shared )
else()
  set( CLIENT_STATIC client-static )
endif()
if( WIN32 OR MINGW )
  if( MINGW )
    set( CLIENT_STATIC ${CLIENT_STATIC} ws2_32 stdc++ )
  else()
    set( CLIENT_STATIC ${CLIENT_STATIC} ws2_32 )
  endif()
endif()

set( LINK_DL )
if( WIN32 OR MINGW )
  set( LINK_DL dlfcn-win32::dl )
else()
  set( LINK_DL dl )
endif()

# libcurl is needed only by the OIDC code (JWKS/discovery fetches).
set( LINK_CURL )
if( ENABLE_OIDC_AUTH )
  find_package( CURL REQUIRED )
  set( LINK_CURL CURL::libcurl )
endif()

set( LINK_M )
if( ( WIN32 AND MINGW ) OR NOT WIN32 )
  set( LINK_M m )
endif()

target_link_libraries( server-static PRIVATE
  ${CLIENT_STATIC}
  OpenSSL::SSL OpenSSL::Crypto
  LibXml2::LibXml2
  ${LINK_MEMCACHED}
  ${LINK_DL}
  ${LINK_CURL}
)

if( BUILD_SHARED_LIBS )
  set( CLIENT_SHARED client-shared plugins-shared )
  if( WIN32 OR MINGW )
    if( MINGW )
      set( CLIENT_SHARED ${CLIENT_SHARED} ws2_32 stdc++ )
    else()
      set( CLIENT_SHARED ${CLIENT_SHARED} ws2_32 )
    endif()
  endif()

  target_link_libraries( server-shared PRIVATE
    ${CLIENT_SHARED}
    OpenSSL::SSL OpenSSL::Crypto
    LibXml2::LibXml2
    ${LINK_MEMCACHED}
    ${LINK_DL}
    ${LINK_CURL}
  )
endif()

# Executable
set( SERVER_LINKING )
if( BUILD_SHARED_LIBS )
  set( SERVER_LINKING client-shared server-shared plugins-shared )
else()
  set( SERVER_LINKING client-static server-static plugins-static )
endif()

target_link_libraries( server-exe PRIVATE
  ${SERVER_LINKING}
  OpenSSL::SSL OpenSSL::Crypto
  LibXml2::LibXml2
  ${LINK_MEMCACHED}
  ${LINK_M}
  ${LINK_DL}
  ${LINK_XDR}
  ${LINK_CURL}
)

if( NOT WIN32 AND NOT MINGW )
  target_link_libraries( server-exe PRIVATE c )
endif()

if( NOT APPLE AND ( NOT WIN32 OR ( WIN32 AND MINGW ) ) )
  target_link_libraries( server-exe PRIVATE gcc_s )
endif()

########################################################################################################################
# Set library properties

uda_install_library( server-static ${PROJECT_NAME}_server )
if( BUILD_SHARED_LIBS )
  uda_install_library( server-shared ${PROJECT_NAME}_server RUNTIME_COMPONENT server )
endif()

########################################################################################################################
# Set executable properties

set_target_properties( server-exe PROPERTIES OUTPUT_NAME ${PROJECT_NAME}_server )

install( TARGETS server-exe
  DESTINATION ${UDA_INSTALL_BINDIR}
  COMPONENT server
)

########################################################################################################################
# Configure server files

string( REPLACE ";" ":" EXTRA_LD_LIBRARY_PATHS "${EXTRA_LD_LIBRARY_PATHS}" )

set( ETC_FILES
  udaserver.sh
  udaserver.cfg
  xinetd.conf
  rc.uda
  README.md
  launchd.udaserver.plist
)

foreach( ETC_FILE ${ETC_FILES} )
  configure_file(
    "${CMAKE_SOURCE_DIR}/source/etc/${ETC_FILE}.in"
    "${CMAKE_BINARY_DIR}/etc/${ETC_FILE}"
    @ONLY
  )
endforeach()

configure_file(
  "${CMAKE_SOURCE_DIR}/source/etc/udagenstruct.conf"
  "${CMAKE_BINARY_DIR}/etc/udagenstruct.conf"
  COPYONLY
)

install(
  FILES
    ${CMAKE_BINARY_DIR}/etc/udaserver.cfg
    ${CMAKE_BINARY_DIR}/etc/xinetd.conf
    ${CMAKE_BINARY_DIR}/etc/README.md
    ${CMAKE_BINARY_DIR}/etc/launchd.udaserver.plist
    ${CMAKE_BINARY_DIR}/etc/udagenstruct.conf
  DESTINATION ${UDA_INSTALL_CONFIGDIR}
  COMPONENT server
)

install(
  DIRECTORY
    ${CMAKE_SOURCE_DIR}/source/etc/machine.d/
  DESTINATION ${UDA_INSTALL_MACHINE_CONFIGDIR}
  COMPONENT server
)

install(
  PROGRAMS
    ${CMAKE_BINARY_DIR}/etc/udaserver.sh
  DESTINATION ${UDA_INSTALL_SERVER_SCRIPTDIR}
  COMPONENT server
)

install(
  DIRECTORY
    ${CMAKE_BINARY_DIR}/etc/plugins.d/
  DESTINATION ${UDA_INSTALL_PLUGIN_FRAGMENTDIR}
  COMPONENT server
)

# Not installed: handshake_deadline.h, landlock.h, serverParseServerSide.h (internal to the server). pluginInterface.h is: it declares the host
# functions (udaInitHostPluginInterface(), udaInvokePlugin(), udaCreatePluginInterface(), ...) for a program that links
# libuda_server and calls plugins; plugins themselves do not link them (libuda_plugins has no server).
set( INSTALL_HEADER_FILES
  applyXML.h
  closeServerSockets.h
  createXDRStream.h
  getPluginAddress.h
  pluginLoader.h
  getServerEnvironment.h
  initPluginList.h
  makeServerRequestBlock.h
  pluginInterface.h
  serverGetData.h
  serverLegacyPlugin.h
  serverPlugin.h
  serverProcessing.h
  serverStartup.h
  serverSubsetData.h
  sleepServer.h
  udaLegacyServer.h
  udaServer.h
  writer.h
)

install( FILES ${INSTALL_HEADER_FILES}
  DESTINATION ${UDA_INSTALL_INCLUDEDIR}/server
  COMPONENT development
)
