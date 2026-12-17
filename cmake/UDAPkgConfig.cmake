# Legacy pkg-config metadata for non-CMake Unix consumers. The CMake package is the supported
# cross-platform interface; generating these files does not require pkg-config.
option( UDA_INSTALL_PKGCONFIG "Install legacy pkg-config metadata (Unix only)" ${UNIX} )

# Writes NAME.pc into the build tree and installs it. The prefix is computed relative to the
# .pc file's own location, so the installed tree can be moved.
function( _uda_configure_pkgconfig NAME SUFFIX DESTINATION OUTPUT_DIR COMPONENT )
  if( IS_ABSOLUTE "${DESTINATION}" )
    set( _PC_DIR "${DESTINATION}" )
  else()
    set( _PC_DIR "${CMAKE_INSTALL_PREFIX}/${DESTINATION}" )
  endif()
  file( RELATIVE_PATH _PC_PREFIX "${_PC_DIR}" "${CMAKE_INSTALL_PREFIX}" )
  set( UDA_PKGCONFIG_PREFIX "\${pcfiledir}/${_PC_PREFIX}" )

  configure_file( "${PROJECT_SOURCE_DIR}/source/etc/${NAME}.pc.in" "${OUTPUT_DIR}/${NAME}${SUFFIX}.pc" @ONLY )
  install( FILES "${OUTPUT_DIR}/${NAME}${SUFFIX}.pc" DESTINATION "${DESTINATION}" COMPONENT ${COMPONENT} )
endfunction()

# Generates the metadata for one library, skipping it when that library is not part of this build.
# The C++ wrapper metadata is also copied to the legacy module directory.
function( _uda_pkgconfig NAME TARGET LIBS_PRIVATE )
  if( NOT TARGET ${TARGET} )
    return()
  endif()

  string( REGEX REPLACE "-static$" "-shared" _SHARED_TARGET "${TARGET}" )
  foreach( _VARIANT IN ITEMS legacy shared )
    if( _VARIANT STREQUAL "shared" )
      if( NOT TARGET ${_SHARED_TARGET} )
        continue()
      endif()
      set( _SUFFIX "-shared" )
      set( _COMPONENT client-runtime )
      if( NAME STREQUAL "uda-plugins" )
        set( _COMPONENT plugins )
      endif()
      set( UDA_PC_LIBS_PRIVATE "" )
    else()
      set( _SUFFIX "" )
      set( _COMPONENT development )
      set( UDA_PC_LIBS_PRIVATE "${LIBS_PRIVATE}" )
    endif()
    if( NAME STREQUAL "uda-plugins" )
      if( _VARIANT STREQUAL "shared" )
        set( _LEGACY_TARGET plugins-legacy-shared )
        set( UDA_PC_PLUGINS_REQUIRES "uda-client-shared" )
      else()
        set( _LEGACY_TARGET plugins-legacy-static )
        set( UDA_PC_PLUGINS_REQUIRES "uda-client" )
      endif()
      set( UDA_PC_PLUGINS_CFLAGS "" )
      if( TARGET ${_LEGACY_TARGET} )
        set( UDA_PC_PLUGINS_LIBS "-luda_plugins_legacy -luda_plugins" )
      else()
        set( UDA_PC_PLUGINS_LIBS "-luda_plugins" )
        set( UDA_PC_PLUGINS_CFLAGS "-DUDA_NO_LEGACY_PLUGIN_API" )
      endif()
    endif()
    _uda_configure_pkgconfig( ${NAME} "${_SUFFIX}" "${UDA_INSTALL_PKGCONFIGDIR}" "${PROJECT_BINARY_DIR}/lib/pkgconfig" ${_COMPONENT} )
    if( NAME MATCHES "cpp$" AND NOT UDA_INSTALL_WRAPPER_PKGCONFIGDIR STREQUAL UDA_INSTALL_PKGCONFIGDIR )
      _uda_configure_pkgconfig( ${NAME} "${_SUFFIX}" "${UDA_INSTALL_WRAPPER_PKGCONFIGDIR}" "${PROJECT_BINARY_DIR}/etc/uda" ${_COMPONENT} )
    endif()
  endforeach()
endfunction()

# The link flags (-L for a directory the compiler does not search by itself, then -l) of the libraries the static archives
# need, for Libs.private. They are not named in Requires.private: pkg-config adds the Cflags of a private requirement to
# --cflags too, so a consumer of the plain modules would need the .pc files, and development headers, of fmt and libxml2.
# With arguments ("TARGET|lib" entries) it describes those libraries instead of the client's.
function( _uda_pc_private_libs OUTVAR )
  set( _FLAGS "" )
  set( _DIRS "" )
  set( _DEPS ${ARGN} )
  if( NOT ARGN )
    foreach( _ENTRY IN ITEMS "OpenSSL::SSL|ssl" "OpenSSL::Crypto|crypto" "fmt::fmt|fmt" )
      list( APPEND _DEPS "${_ENTRY}" )
    endforeach()
    if( NOT CLIENT_ONLY )
      list( APPEND _DEPS "LibXml2::LibXml2|xml2" )
    endif()
    if( UDA_PACKAGE_NEEDS_LIBMEMCACHED )
      list( APPEND _DEPS "LibMemcached::LibMemcached|memcached" )
    endif()
  endif()
  foreach( _DEP IN LISTS _DEPS )
    string( REPLACE "|" ";" _DEP "${_DEP}" )
    list( GET _DEP 0 _TARGET )
    list( GET _DEP 1 _LIB )
    # Imported targets are directory-scoped: the subdirectories that use these packages found them, but this function runs
    # in the top-level directory, so find them again (quietly: the cache holds the earlier results) to read their locations.
    if( NOT TARGET ${_TARGET} )
      string( REGEX REPLACE "::.*" "" _PACKAGE "${_TARGET}" )
      find_package( ${_PACKAGE} QUIET )
    endif()
    if( TARGET ${_TARGET} )
      foreach( _PROP IN ITEMS IMPORTED_LOCATION IMPORTED_LOCATION_RELEASE IMPORTED_LOCATION_NONE IMPORTED_LOCATION_RELWITHDEBINFO
                                IMPORTED_LOCATION_DEBUG IMPORTED_LOCATION_MINSIZEREL )
        get_target_property( _LOC ${_TARGET} ${_PROP} )
        if( _LOC )
          get_filename_component( _DIR "${_LOC}" DIRECTORY )
          if( NOT _DIR IN_LIST CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES AND NOT _DIR IN_LIST _DIRS )
            list( APPEND _DIRS "${_DIR}" )
          endif()
          break()
        endif()
      endforeach()
    endif()
    string( APPEND _FLAGS " -l${_LIB}" )
  endforeach()
  set( _L "" )
  foreach( _DIR IN LISTS _DIRS )
    string( APPEND _L " -L${_DIR}" )
  endforeach()
  string( STRIP "${_L}${_FLAGS}" _OUT )
  set( ${OUTVAR} "${_OUT}" PARENT_SCOPE )
endfunction()

function( uda_install_pkgconfig )
  if( NOT UDA_INSTALL_PKGCONFIG )
    return()
  endif()
  if( NOT UNIX )
    message( FATAL_ERROR
      "UDA pkg-config metadata supports Unix toolchains only. "
      "Use -DUDA_INSTALL_PKGCONFIG=OFF and find_package(UDA CONFIG) on Windows." )
  endif()

  # Public requirements follow the public headers. Everything else is needed only to link the archives.
  set( UDA_PC_REQUIRES "" )
  if( UDA_PACKAGE_NEEDS_TIRPC )
    set( UDA_PC_REQUIRES "libtirpc" )
  endif()

  # The libraries behind the private requirements, as Libs.private (see _uda_pc_private_libs)
  _uda_pc_private_libs( _PRIVATE_LIBS )
  # No Requires.private: a private requirement's Cflags reach --cflags, which would make fmt and libxml2 (their .pc files and
  # headers) a requirement of every consumer, shared or static.

  string( REPLACE ";" " " _THREAD_LIBS "${CMAKE_THREAD_LIBS_INIT}" )
  string( STRIP "${_PRIVATE_LIBS} ${_THREAD_LIBS}" _LIBS_PRIVATE )

  # Archives that load plugins also need the system libraries that dlopen-based code uses.
  set( _SYSTEM_LIBS_PRIVATE "" )
  foreach( _SYSTEM_LIB IN LISTS CMAKE_DL_LIBS )
    string( APPEND _SYSTEM_LIBS_PRIVATE " -l${_SYSTEM_LIB}" )
  endforeach()
  if( NOT APPLE )
    string( APPEND _SYSTEM_LIBS_PRIVATE " -lm" )
  endif()
  if( UDA_STDFS_LIBRARY )
    string( APPEND _SYSTEM_LIBS_PRIVATE " -l${UDA_STDFS_LIBRARY}" )
  endif()
  # libuda_plugins.a needs fmt and libxml2, so it comes before them on the link line (GNU ld reads archives once)
  string( STRIP "-luda_plugins ${_LIBS_PRIVATE}${_SYSTEM_LIBS_PRIVATE}" _FAT_LIBS_PRIVATE )
  string( STRIP "${_LIBS_PRIVATE}${_SYSTEM_LIBS_PRIVATE}" _PLUGINS_LIBS_PRIVATE )

  # Each archive is self-contained rather than depending on uda-client, which would pull in a second client copy.
  _uda_pkgconfig( uda-client      client-static        "${_LIBS_PRIVATE}" )
  _uda_pkgconfig( uda-cpp         uda_cpp-static       "${_LIBS_PRIVATE}" )
  _uda_pkgconfig( uda-fat-client  fatclient-static     "${_FAT_LIBS_PRIVATE}" )
  _uda_pkgconfig( uda-fat-cpp     fatuda_cpp-static    "${_FAT_LIBS_PRIVATE}" )
  # libuda_plugins does not need the server, so (unlike 2.9.3, which linked libuda_server) uda-plugins requires
  # uda-client publicly: plugins that use the client API link it with plain `pkg-config --libs`, shared builds included.
  # Until 3.0 it comes with libuda_plugins_legacy, so plugins still using the deprecated API build unchanged, and
  # without deprecation warnings unless the plugin defines UDA_PLUGIN_DEPRECATION_WARNINGS. The flags depend on the
  # variant (see _uda_pkgconfig): the -shared module requires uda-client-shared and the shared legacy library.
  _uda_pkgconfig( uda-plugins     plugins-static       "${_PLUGINS_LIBS_PRIVATE}" )
  # The Cap'n Proto serialisation library has its own module (2.9.3 added -luda_serialisation to uda-client.pc): the client
  # libraries do not use it, but programs and plugins that call its API do. The header needs nothing but the C++ library; the
  # archive needs Cap'n Proto, which the shared library has linked in.
  if( TARGET serialisation-static )
    _uda_pc_private_libs( _CAPNP_LIBS "CapnProto::capnp|capnp" "CapnProto::kj|kj" )
    string( STRIP "${_CAPNP_LIBS} ${_THREAD_LIBS}" _SERIALISATION_LIBS_PRIVATE )
    _uda_pkgconfig( uda-serialisation serialisation-static "${_SERIALISATION_LIBS_PRIVATE}" )
  endif()
endfunction()
