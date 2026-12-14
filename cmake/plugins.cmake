include_guard( GLOBAL )

macro( filter_lib_list INPUT OUTPUT GOOD BAD )
  set( LIB_LST ${INPUT} )
  set( USE_LIB YES )
  foreach( ELEMENT IN LISTS LIB_LST )
    # Expected sequence [<build_type>] <lib> [[<build_type>] <lib>] [...]
    if( "${ELEMENT}" STREQUAL "general" OR "${ELEMENT}" STREQUAL "${GOOD}" )
      set( USE_LIB YES )
    elseif( "${ELEMENT}" STREQUAL "${BAD}" )
      set( USE_LIB NO )
    elseif( USE_LIB )
      list( APPEND ${OUTPUT} ${ELEMENT} )
    else()
      set( USE_LIB YES )
    endif()
  endforeach()
endmacro( filter_lib_list )

# Builds, installs and registers one plugin. A function, so its settings stay out of the calling
# directory's scope.
#
# Used both in the UDA source tree (source/plugins, which sets _UDA_PLUGIN_REGISTRY and the UDA_PLUGIN_INSTALL_*
# directories, and registers the plugin in the combined udaPlugins.conf and udaPlugins.test.conf) and, installed as UDAPlugins.cmake, from
# outside it after find_package( UDA CONFIG REQUIRED COMPONENTS Plugin ), which provides UDA::plugins, UDA::client_shared
# and (when the package has the deprecated plugin API) UDA::plugins_legacy.
function( uda_plugin )

  if( DEFINED _UDA_PLUGIN_REGISTRY )
    set( UDA_IN_TREE TRUE )
    set( UDA_PLUGINS_LIB plugins-shared )
    set( UDA_PLUGINS_LEGACY_LIB plugins-legacy-shared )
    set( UDA_CLIENT_LIB client-shared )
    find_package( OpenSSL REQUIRED )
    if( WIN32 OR MINGW )
      find_package( XDR REQUIRED )
      find_package( dlfcn-win32 CONFIG REQUIRED )
    endif()
  else()
    set( UDA_IN_TREE FALSE )
    set( UDA_PLUGINS_LIB UDA::plugins )
    set( UDA_PLUGINS_LEGACY_LIB UDA::plugins_legacy )
    set( UDA_CLIENT_LIB UDA::client_shared )
    if( NOT TARGET UDA::plugins )
      message( FATAL_ERROR "uda_plugin requires the shared UDA plugin SDK. Use find_package(UDA CONFIG REQUIRED COMPONENTS Plugin)." )
    endif()
  endif()

  # LINK_CLIENT: the plugin uses the UDA client API (e.g. to make downstream requests). Other plugins link only the
  # plugin support library (libuda_plugins), and must report through the plugin interface.
  # LEGACY_API: the plugin still uses the deprecated plugin API (addIdamError(), UDA_LOG, RAISE_PLUGIN_ERROR, ...),
  # which libuda_plugins_legacy provides until 3.0. Without it that API is not declared (UDA_NO_LEGACY_PLUGIN_API).
  # NO_INSTALL: a plugin that exists only to be tested. It is built, but neither installed nor added to the combined
  # udaPlugins.conf, so no default server registers it; its own udaPlugins_<NAME>.conf is written in the build tree for a
  # test to register.
  # TEST_PLUGIN: a plugin that exists to test the server (TESTPLUGIN, TEMPLATEPLUGIN, LEGACYTEST). It is installed, with its
  # own udaPlugins_<NAME>.conf, but registered only in udaPlugins.test.conf, not in the default udaPlugins.conf, so no
  # default server runs it. An administrator who wants it points UDA_PLUGIN_CONFIG at udaPlugins.test.conf, or runs
  # "install_plugin install <NAME>".
  set( optionArgs LINK_CLIENT LEGACY_API NO_INSTALL TEST_PLUGIN )
  set( oneValueArgs NAME LIBNAME ENTRY_FUNC DESCRIPTION EXAMPLE CONFIG_FILE TYPE EXTENSION VERSION INTERFACE_VERSION )
  set( multiValueArgs SOURCES EXTRA_INCLUDE_DIRS EXTRA_LINK_DIRS EXTRA_LINK_LIBS EXTRA_DEFINITIONS EXTRA_INSTALL_FILES EXTRA_NAMES )
  cmake_parse_arguments( PARSE_ARGV 0 PLUGIN "${optionArgs}" "${oneValueArgs}" "${multiValueArgs}" )
  if( NOT PLUGIN_NAME OR NOT PLUGIN_LIBNAME OR NOT PLUGIN_ENTRY_FUNC OR NOT PLUGIN_SOURCES )
    message( FATAL_ERROR "uda_plugin requires NAME, LIBNAME, ENTRY_FUNC and SOURCES." )
  endif()

  if( PLUGIN_NO_INSTALL AND ( PLUGIN_EXTRA_INSTALL_FILES OR PLUGIN_CONFIG_FILE ) )
    message( FATAL_ERROR "plugin ${PLUGIN_NAME}: NO_INSTALL cannot be combined with EXTRA_INSTALL_FILES or CONFIG_FILE" )
  endif()

  if( NOT PLUGIN_VERSION )
    set( PLUGIN_VERSION "0.0.0" )
  endif()
  # Maximum plugin interface version the plugin binary supports (version 2 adds host-owned logging). It is written
  # into the generated registration config and given to the plugin's code as UDA_PLUGIN_REGISTERED_INTERFACE_VERSION,
  # so the two cannot disagree.
  # The server calls the plugin with the lower of this and its own version; see udaNegotiatePluginInterfaceVersion in
  # pluginStructs.h.
  if( NOT PLUGIN_INTERFACE_VERSION )
    set( PLUGIN_INTERFACE_VERSION 1 )
  endif()
  if( "${PLUGIN_TYPE}" STREQUAL "" )
    set( PLUGIN_TYPE function )
  elseif( NOT PLUGIN_TYPE MATCHES "^(file|function|server)$" )
    message( FATAL_ERROR "unknown plugin type for plugin ${PLUGIN_NAME}: ${PLUGIN_TYPE}" )
  endif()
  if( "${PLUGIN_EXTENSION}" STREQUAL "" )
    set( PLUGIN_EXTENSION "*" )
  endif()

  # link_directories() only affects targets created after it, in this directory.
  foreach( LINK_DIR ${PLUGIN_EXTRA_LINK_DIRS} )
    link_directories( ${LINK_DIR} )
  endforeach()

  add_library( ${PLUGIN_LIBNAME} SHARED ${PLUGIN_SOURCES} )
  set_target_properties( ${PLUGIN_LIBNAME}
    PROPERTIES
    BUILD_WITH_INSTALL_RPATH TRUE
    SOVERSION ${PLUGIN_VERSION}
    VERSION ${PLUGIN_VERSION}
  )
  if( WIN32 )
    set_target_properties( ${PLUGIN_LIBNAME} PROPERTIES IMPORT_SUFFIX ${IMPLIB_SUFFIX} )
  endif()
  # A plugin carries the plugin ABI stamp (pluginStructs.h). The UDA tree suppresses it for everything else
  # (UDA_PLUGIN_NO_ABI_STAMP, defined in the top level CMakeLists.txt), so ask for it here.
  target_compile_definitions( ${PLUGIN_LIBNAME} PRIVATE UDA_PLUGIN_ABI_STAMP )

  # Report unresolved symbols when the plugin is linked, not when the server loads it. Gated on the GNU compiler
  # variables, not on Clang: Clang is deliberately left as it was in tree, so do not widen this to the compiler id.
  if( NOT APPLE AND NOT WIN32 AND NOT MINGW AND ( CMAKE_COMPILER_IS_GNUCC OR CMAKE_COMPILER_IS_GNUCXX ) )
    set_property( TARGET ${PLUGIN_LIBNAME} APPEND_STRING PROPERTY LINK_FLAGS " -Wl,-z,defs" )
  endif()

  # An installed plugin gets the UDA headers from UDA::plugins
  if( UDA_IN_TREE )
    target_include_directories( ${PLUGIN_LIBNAME} PRIVATE ${CMAKE_SOURCE_DIR}/source )
    target_include_directories( ${PLUGIN_LIBNAME} SYSTEM PRIVATE /opt/local/include )
  endif()
  target_include_directories( ${PLUGIN_LIBNAME} SYSTEM PRIVATE ${PLUGIN_EXTRA_INCLUDE_DIRS} )

  target_compile_definitions( ${PLUGIN_LIBNAME} PRIVATE SERVERBUILD
    UDA_PLUGIN_REGISTERED_INTERFACE_VERSION=${PLUGIN_INTERFACE_VERSION} ${PLUGIN_EXTRA_DEFINITIONS} )
  if( NOT PLUGIN_LEGACY_API )
    target_compile_definitions( ${PLUGIN_LIBNAME} PRIVATE UDA_NO_LEGACY_PLUGIN_API )
  endif()
  if( CMAKE_SIZEOF_VOID_P EQUAL 8 )
    target_compile_definitions( ${PLUGIN_LIBNAME} PRIVATE A64 )
  endif()

  set( LIBRARIES ${UDA_PLUGINS_LIB} )
  if( UDA_IN_TREE )
    list( APPEND LIBRARIES OpenSSL::SSL OpenSSL::Crypto )
  endif()
  if( PLUGIN_LINK_CLIENT )
    set( LIBRARIES ${UDA_CLIENT_LIB} ${LIBRARIES} )
  endif()
  if( PLUGIN_LEGACY_API )
    if( UDA_IN_TREE AND NOT UDA_LEGACY_PLUGIN_API )
      message( FATAL_ERROR "Plugin ${PLUGIN_NAME} uses LEGACY_API but UDA_LEGACY_PLUGIN_API is OFF" )
    elseif( NOT UDA_IN_TREE AND NOT TARGET ${UDA_PLUGINS_LEGACY_LIB} )
      message( FATAL_ERROR "Plugin ${PLUGIN_NAME} uses LEGACY_API but this UDA package was built without the "
        "deprecated plugin API (libuda_plugins_legacy)" )
    endif()
    # First, so that the legacy names (addIdamError(), ...) bind here and not to the client library's own copies,
    # which the server never reads
    set( LIBRARIES ${UDA_PLUGINS_LEGACY_LIB} ${LIBRARIES} )
  endif()
  if( UDA_IN_TREE AND ENABLE_CAPNP )
    list( APPEND LIBRARIES serialisation-static )
  elseif( NOT UDA_IN_TREE AND TARGET UDA::serialisation )
    list( APPEND LIBRARIES UDA::serialisation )
  endif()
  if( WIN32 OR MINGW )
    list( APPEND LIBRARIES XDR::XDR dlfcn-win32::dl )
    if( MINGW )
      list( APPEND LIBRARIES stdc++ )
    endif()
  elseif( TIRPC_FOUND )
    # TIRPC::TIRPC also supplies the -D__TIRPC__ definition.
    list( APPEND LIBRARIES TIRPC::TIRPC )
  else()
    list( APPEND LIBRARIES dl stdc++ )
  endif()
  filter_lib_list( "${PLUGIN_EXTRA_LINK_LIBS}" FILTERED_LINK_LIBS debug optimized )
  target_link_libraries( ${PLUGIN_LIBNAME} PRIVATE ${LIBRARIES} ${FILTERED_LINK_LIBS} )

  # Recorded for the plugin_link_guard test (test/CMakeLists.txt)
  if( PLUGIN_LEGACY_API )
    set_property( GLOBAL APPEND PROPERTY UDA_LEGACY_PLUGIN_TARGETS ${PLUGIN_LIBNAME} )
  elseif( PLUGIN_LINK_CLIENT )
    set_property( GLOBAL APPEND PROPERTY UDA_CLIENT_PLUGIN_TARGETS ${PLUGIN_LIBNAME} )
  else()
    set_property( GLOBAL APPEND PROPERTY UDA_STATELESS_PLUGIN_TARGETS ${PLUGIN_LIBNAME} )
  endif()

  # NO_INSTALL plugins (test plugins) are neither installed nor registered in the combined configuration
  if( NOT PLUGIN_NO_INSTALL )
    install(
      TARGETS ${PLUGIN_LIBNAME}
      DESTINATION "${UDA_PLUGIN_INSTALL_LIBDIR}"
      COMPONENT plugins
    )
    install(
      FILES "${CMAKE_CURRENT_BINARY_DIR}/udaPlugins_${PLUGIN_NAME}.conf"
      DESTINATION "${UDA_PLUGIN_INSTALL_CONFIGDIR}"
      COMPONENT plugins
    )
    # The names of the installed per-plugin conf files, which packaging.cmake lists as package conffiles. Only what is
    # installed: a file written to the build tree but not installed (NO_INSTALL) must not be listed.
    set_property( GLOBAL APPEND PROPERTY UDA_INSTALLED_PLUGIN_CONF_FILES "udaPlugins_${PLUGIN_NAME}.conf" )
  endif()
  foreach( INSTALL_FILE IN LISTS PLUGIN_EXTRA_INSTALL_FILES )
    set( INSTALL_DIR "${UDA_PLUGIN_INSTALL_CONFIGDIR}" )
    if( NOT IS_ABSOLUTE "${INSTALL_FILE}" )
      get_filename_component( RELATIVE_DIR "${INSTALL_FILE}" DIRECTORY )
      string( APPEND INSTALL_DIR "/${RELATIVE_DIR}" )
    endif()
    install(
      FILES "${INSTALL_FILE}"
      DESTINATION "${INSTALL_DIR}"
      COMPONENT plugins
    )
  endforeach()

  # Plugin registration, one line per name, written to the plugin's own file and the combined udaPlugins.conf (a TEST_PLUGIN only in udaPlugins.test.conf):
  #targetFormat, formatClass="function", librarySymbol, libraryName, methodName, interface, cachePermission, publicUse, description, example
  if( APPLE )
    set( EXT_NAME "dylib" )
  elseif( WIN32 OR MINGW )
    set( EXT_NAME "dll" )
  else()
    set( EXT_NAME "so" )
  endif()
  set( _CONF "" )
  foreach( _NAME IN ITEMS ${PLUGIN_NAME} ${PLUGIN_EXTRA_NAMES} )
    string( APPEND _CONF "${_NAME}, ${PLUGIN_TYPE}, ${PLUGIN_ENTRY_FUNC}, lib${PLUGIN_LIBNAME}.${EXT_NAME}, "
      "${PLUGIN_EXTENSION}, ${PLUGIN_INTERFACE_VERSION}, 1, 1, ${PLUGIN_DESCRIPTION}, ${PLUGIN_EXAMPLE}\n" )
  endforeach()
  file( WRITE "${CMAKE_CURRENT_BINARY_DIR}/udaPlugins_${PLUGIN_NAME}.conf" "${_CONF}" )
  if( UDA_IN_TREE )
    if( NOT PLUGIN_NO_INSTALL )
      file( APPEND "${_UDA_PLUGIN_TEST_REGISTRY}" "${_CONF}" )
      if( NOT PLUGIN_TEST_PLUGIN )
        file( APPEND "${_UDA_PLUGIN_REGISTRY}" "${_CONF}" )
      endif()
    endif()
    # Installed whether or not this plugin has a fragment (see source/server/CMakeLists.txt)
    file( MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/etc/plugins.d" )
  endif()

  if( NOT "${PLUGIN_CONFIG_FILE}" STREQUAL "" )
    if( UDA_IN_TREE )
      set( FRAGMENT "${CMAKE_BINARY_DIR}/etc/plugins.d/${PLUGIN_CONFIG_FILE}" )
    else()
      set( FRAGMENT "${CMAKE_CURRENT_BINARY_DIR}/${PLUGIN_CONFIG_FILE}" )
    endif()
    configure_file(
      "${CMAKE_CURRENT_LIST_DIR}/${PLUGIN_CONFIG_FILE}.in"
      "${FRAGMENT}"
      @ONLY
    )
    if( NOT UDA_IN_TREE )
      install( FILES "${FRAGMENT}" DESTINATION "${UDA_PLUGIN_INSTALL_FRAGMENTDIR}" COMPONENT plugins )
    endif()
  endif()

endfunction()
