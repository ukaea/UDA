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
function( uda_plugin )

  find_package( OpenSSL REQUIRED )
  if( WIN32 OR MINGW )
    find_package( XDR REQUIRED )
    find_package( dlfcn-win32 CONFIG REQUIRED )
  endif()

  # LINK_CLIENT: the plugin uses the UDA client API (e.g. to make downstream requests). Other plugins link only the
  # plugin support library (libuda_plugins), and must report through the plugin interface.
  # LEGACY_API: the plugin still uses the deprecated plugin API (addIdamError(), UDA_LOG, RAISE_PLUGIN_ERROR, ...),
  # which libuda_plugins_legacy provides until 3.0. Without it that API is not declared (UDA_NO_LEGACY_PLUGIN_API).
  set( optionArgs LINK_CLIENT LEGACY_API )
  set( oneValueArgs NAME LIBNAME ENTRY_FUNC DESCRIPTION EXAMPLE CONFIG_FILE TYPE EXTENSION VERSION INTERFACE_VERSION )
  set( multiValueArgs SOURCES EXTRA_INCLUDE_DIRS EXTRA_LINK_DIRS EXTRA_LINK_LIBS EXTRA_DEFINITIONS EXTRA_INSTALL_FILES EXTRA_NAMES )
  cmake_parse_arguments( PLUGIN "${optionArgs}" "${oneValueArgs}" "${multiValueArgs}" "${ARGN}" )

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
  # Report unresolved symbols when the plugin is linked, not when the server loads it.
  if( NOT APPLE AND NOT WIN32 AND NOT MINGW AND CMAKE_COMPILER_IS_GNUCC )
    set_property( TARGET ${PLUGIN_LIBNAME} APPEND_STRING PROPERTY LINK_FLAGS " -Wl,-z,defs" )
  endif()

  target_include_directories( ${PLUGIN_LIBNAME} PRIVATE ${CMAKE_SOURCE_DIR}/source )
  target_include_directories( ${PLUGIN_LIBNAME} SYSTEM PRIVATE /opt/local/include ${PLUGIN_EXTRA_INCLUDE_DIRS} )

  target_compile_definitions( ${PLUGIN_LIBNAME} PRIVATE SERVERBUILD
    UDA_PLUGIN_REGISTERED_INTERFACE_VERSION=${PLUGIN_INTERFACE_VERSION} ${PLUGIN_EXTRA_DEFINITIONS} )
  if( NOT PLUGIN_LEGACY_API )
    target_compile_definitions( ${PLUGIN_LIBNAME} PRIVATE UDA_NO_LEGACY_PLUGIN_API )
  endif()
  if( CMAKE_SIZEOF_VOID_P EQUAL 8 )
    target_compile_definitions( ${PLUGIN_LIBNAME} PRIVATE A64 )
  endif()

  set( LIBRARIES plugins-shared OpenSSL::SSL OpenSSL::Crypto )
  if( PLUGIN_LINK_CLIENT )
    set( LIBRARIES client-shared ${LIBRARIES} )
  endif()
  if( PLUGIN_LEGACY_API )
    if( NOT UDA_LEGACY_PLUGIN_API )
      message( FATAL_ERROR "Plugin ${PLUGIN_NAME} uses LEGACY_API but UDA_LEGACY_PLUGIN_API is OFF" )
    endif()
    # First, so that the legacy names (addIdamError(), ...) bind here and not to the client library's own copies,
    # which the server never reads
    set( LIBRARIES plugins-legacy-shared ${LIBRARIES} )
  endif()
  if( ENABLE_CAPNP )
    list( APPEND LIBRARIES serialisation-static )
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

  install(
    TARGETS ${PLUGIN_LIBNAME}
    DESTINATION ${UDA_INSTALL_PLUGINDIR}
    COMPONENT plugins
  )
  install(
    FILES ${CMAKE_CURRENT_BINARY_DIR}/udaPlugins_${PLUGIN_NAME}.conf
    DESTINATION ${UDA_INSTALL_PLUGIN_CONFIGDIR}
    COMPONENT plugins
  )
  foreach( INSTALL_FILE ${PLUGIN_EXTRA_INSTALL_FILES} )
    get_filename_component( INSTALL_DIR ${INSTALL_FILE} DIRECTORY )
    install(
      FILES ${INSTALL_FILE}
      DESTINATION ${UDA_INSTALL_PLUGIN_CONFIGDIR}/${INSTALL_DIR}
      COMPONENT plugins
    )
  endforeach()

  # Plugin registration, one line per name, written to the plugin's own file and the combined udaPlugins.conf:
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
  file( APPEND "${CMAKE_CURRENT_BINARY_DIR}/../udaPlugins.conf" "${_CONF}" )

  file( MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/etc/plugins.d" )
  if( NOT "${PLUGIN_CONFIG_FILE}" STREQUAL "" )
    configure_file(
      "${CMAKE_CURRENT_LIST_DIR}/${PLUGIN_CONFIG_FILE}.in"
      "${CMAKE_BINARY_DIR}/etc/plugins.d/${PLUGIN_CONFIG_FILE}"
      @ONLY
    )
  endif()

endfunction()
