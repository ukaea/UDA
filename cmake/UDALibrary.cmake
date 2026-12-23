# Naming, versioning and installation shared by every UDA library variant.
#
#   uda_install_library( <target> <base-name> [EXPORT <export-set>] [RUNTIME_COMPONENT <component>] )
#
# SOVERSION is UDA_SOVERSION (cmake/UDAInstallDirs.cmake), the version of the last ABI change, not the product
# version; on Windows it is also the DLL name suffix.
# Static archives are named <base-name> plus UDA_STATIC_LIB_SUFFIX and installed with the
# development component. Shared libraries are named <base-name>, carry the project version and
# SOVERSION, use the Windows import-library suffix, and are installed with RUNTIME_COMPONENT
# (default client-runtime). EXPORT adds the installed target to an export set.
function( uda_install_library TARGET NAME )
  cmake_parse_arguments( PARSE_ARGV 2 ARG "NOT_ABI" "EXPORT;RUNTIME_COMPONENT" "" )

  get_target_property( _type ${TARGET} TYPE )
  if( _type STREQUAL "STATIC_LIBRARY" )
    set_target_properties( ${TARGET} PROPERTIES OUTPUT_NAME ${NAME}${UDA_STATIC_LIB_SUFFIX} )
    set( _component development )
  else()
    # NOT_ABI is for a library that is loaded by name and linked against nothing UDA-versioned (the Java JNI library,
    # which has the client built in): it keeps the product major as its SOVERSION and its plain DLL name.
    set( _soversion ${UDA_SOVERSION} )
    if( ARG_NOT_ABI )
      set( _soversion ${PROJECT_VERSION_MAJOR} )
    endif()
    uda_library_version( _version ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH} )
    if( ARG_NOT_ABI )
      set( _version ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH} )
    endif()
    set_target_properties( ${TARGET} PROPERTIES
      OUTPUT_NAME ${NAME}
      VERSION ${_version}
      SOVERSION ${_soversion}
    )
    if( WIN32 )
      set_target_properties( ${TARGET} PROPERTIES IMPORT_SUFFIX ${IMPLIB_SUFFIX} )
    endif()
    if( WIN32 AND NOT ARG_NOT_ABI )
      # Windows has no SONAME: the ABI version goes in the DLL's name (uda_client-2.10.dll) so that the loader refuses a
      # binary built for another ABI. The import library keeps its name (uda_client.lib).
      set_target_properties( ${TARGET} PROPERTIES RUNTIME_OUTPUT_NAME ${NAME}-${UDA_SOVERSION} )
    endif()
    set( _component client-runtime )
    if( ARG_RUNTIME_COMPONENT )
      set( _component ${ARG_RUNTIME_COMPONENT} )
    endif()
  endif()

  set( _export )
  if( ARG_EXPORT )
    set( _export EXPORT ${ARG_EXPORT} )
  endif()
  # COMPONENT is given before the artifact kinds so that it applies to all of them: after ARCHIVE it would bind to
  # ARCHIVE alone, leaving the runtime libraries in the default component.
  install( TARGETS ${TARGET} ${_export}
    COMPONENT ${_component}
    RUNTIME DESTINATION ${UDA_INSTALL_BINDIR}
    LIBRARY DESTINATION ${UDA_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${UDA_INSTALL_LIBDIR}
  )
endfunction()
