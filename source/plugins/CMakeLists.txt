########################################################################################################################
# Dependencies

find_package( LibXml2 REQUIRED )
find_package( fmt REQUIRED )
find_package( Boost REQUIRED )

if( WIN32 OR MINGW )
  find_package( XDR REQUIRED )
  find_package( dlfcn-win32 CONFIG REQUIRED )
else()
  find_package( TIRPC QUIET )
endif()


configure_file(
  "${CMAKE_SOURCE_DIR}/source/etc/udaPlugins.conf.in"
  "${CMAKE_CURRENT_BINARY_DIR}/udaPlugins.conf"
  COPYONLY
)

configure_file(
  "${CMAKE_SOURCE_DIR}/source/etc/test_plugin.cpp.in"
  "${CMAKE_CURRENT_BINARY_DIR}/test_plugin.cpp"
  @ONLY
)

install(
  FILES
    ${CMAKE_CURRENT_BINARY_DIR}/udaPlugins.conf
    ${CMAKE_CURRENT_BINARY_DIR}/test_plugin.cpp
  DESTINATION
    ${UDA_INSTALL_PLUGIN_CONFIGDIR}
  COMPONENT plugins
)

file( MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/server/plugins.d" )

# Before the plugin directories, which test it (see libuda_plugins_legacy below)
option( UDA_LEGACY_PLUGIN_API "Build libuda_plugins_legacy, the deprecated plugin API (removed in 3.0)" ON )

if( DEFINED BUILD_PLUGINS )
  foreach( PLUGIN IN ITEMS ${BUILD_PLUGINS} )
    add_subdirectory( ${PLUGIN} )
  endforeach( PLUGIN )
else()
  add_subdirectory( bytes )
  add_subdirectory( help )
  add_subdirectory( legacytest )
  add_subdirectory( template )
  add_subdirectory( testplugin )
  add_subdirectory( uda )
endif( DEFINED BUILD_PLUGINS )

set( SOURCE_FILES
  managePluginFiles.cpp
  udaPlugin.cpp
  utils.cpp
  # Pure functions over the verified claims (authPayloadPath() and friends): no state, so a copy here is harmless
  ${CMAKE_SOURCE_DIR}/source/authentication/claim_access.cpp
)

set( HEADER_FILES
  managePluginFiles.h
  pluginStructs.h
  udaPlugin.h
  udaPluginFiles.h
  utils.h
)

add_library( plugins-objects OBJECT ${SOURCE_FILES} ${HEADER_FILES} )
target_include_directories( plugins-objects PRIVATE ${CMAKE_SOURCE_DIR}/source )
# No error stack or logger of its own: reports only through the plugin interface or a UDA_DIAGNOSTICS context
target_compile_definitions( plugins-objects PRIVATE SERVERBUILD UDA_COMMON_BUILD )

# The plugin support library carries the stateless common objects (shared helpers plugins use) and the server-support
# objects (subsetting for nested callPlugin()). It never links the client or server, so it has no copy of their
# logger or error-stack state.
set( PLUGINS_OBJ
  $<TARGET_OBJECTS:plugins-objects>
  $<TARGET_OBJECTS:clientserver-common-objects>
  $<TARGET_OBJECTS:structures-common-objects>
  $<TARGET_OBJECTS:server-support-common-objects>
)
# udaPlugin.cpp reads verified JWT claims through claim_access, which uses nlohmann.
target_link_libraries( plugins-objects PRIVATE nlohmann_json::nlohmann_json )
add_library( plugins-static STATIC ${PLUGINS_OBJ} )
if( BUILD_SHARED_LIBS )
  add_library( plugins-shared SHARED ${PLUGINS_OBJ} )
endif()

set( LINK_LIB LibXml2::LibXml2 fmt::fmt )
if( WIN32 OR MINGW )
  if( MINGW )
    set( LINK_LIB ${LINK_LIB} XDR::XDR ws2_32 dlfcn-win32::dl stdc++ )
  else()
    set( LINK_LIB ${LINK_LIB} XDR::XDR ws2_32 dlfcn-win32::dl )
  endif()
elseif( TIRPC_FOUND )
  set( LINK_LIB ${LINK_LIB} TIRPC::TIRPC )
endif()

# Objects need the same headers and dependencies as the archives that contain them.
target_link_libraries( plugins-objects PRIVATE ${LINK_LIB} Boost::boost )

target_link_libraries( plugins-static PRIVATE
  ${LINK_LIB}
)

if( BUILD_SHARED_LIBS )
  target_link_libraries( plugins-shared PRIVATE
    ${LINK_LIB}
    ${UDA_STDFS_LIBRARY}
  )
endif()

uda_install_library( plugins-static ${PROJECT_NAME}_plugins )
if( BUILD_SHARED_LIBS )
  uda_install_library( plugins-shared ${PROJECT_NAME}_plugins RUNTIME_COMPONENT plugins )
endif()

install( FILES ${HEADER_FILES}
  DESTINATION ${UDA_INSTALL_INCLUDEDIR}/plugins
  COMPONENT development
)

########################################################################################################################
# libuda_plugins_legacy: the deprecated plugin API (addIdamError(), UDA_LOG, RAISE_PLUGIN_ERROR, makeRequestData(),
# ...) for plugins that have not moved to the plugin interface. To be removed in 3.0. It holds an error stack and log
# hook of its own, which the server reaches through legacy/legacyPluginHooks.h, and links only libuda_plugins.

if( UDA_LEGACY_PLUGIN_API )
  add_library( plugins-legacy-static STATIC legacy/legacyPluginApi.cpp )
  set( PLUGINS_LEGACY_TARGETS plugins-legacy-static )
  if( BUILD_SHARED_LIBS )
    add_library( plugins-legacy-shared SHARED legacy/legacyPluginApi.cpp )
    list( APPEND PLUGINS_LEGACY_TARGETS plugins-legacy-shared )
  endif()
  foreach( target ${PLUGINS_LEGACY_TARGETS} )
    target_include_directories( ${target} PRIVATE ${CMAKE_SOURCE_DIR}/source )
    target_compile_definitions( ${target} PRIVATE SERVERBUILD )
    target_link_libraries( ${target} PRIVATE ${LINK_LIB} Boost::boost )
  endforeach()
  target_link_libraries( plugins-legacy-static PRIVATE plugins-static )
  uda_install_library( plugins-legacy-static ${PROJECT_NAME}_plugins_legacy )
  if( BUILD_SHARED_LIBS )
    target_link_libraries( plugins-legacy-shared PRIVATE plugins-shared )
    uda_install_library( plugins-legacy-shared ${PROJECT_NAME}_plugins_legacy RUNTIME_COMPONENT plugins )
  endif()
endif()


