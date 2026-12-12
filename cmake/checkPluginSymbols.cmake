# Link guard for the plugin libraries.
#
# 1. LIBS (libuda_plugins and every built-in plugin) must not define the client/server logger,
#    error-stack or server entry points: each defining library would hold its own copy of that state (a separate
#    instance on macOS and Windows), so errors and diagnostics recorded through it never reach the server.
# 2. STATELESS_LIBS (libuda_plugins and plugins that opt in to neither LINK_CLIENT nor LEGACY_API) must not even
#    reference the library-global logger or error stack, and must not depend on libuda_client: they report only
#    through the plugin interface or an explicit UDA_DIAGNOSTICS context.
# 3. LEGACY_LIB (libuda_plugins_legacy, if built) provides the deprecated plugin API and so defines those names
#    itself, but must depend on neither libuda_client nor libuda_server.
# 4. Nothing checked here may depend on libuda_server.
#
# Usage: cmake -DNM=<nm> -DDEPS_TOOL=<otool|readelf> -DLIBS="<lib1>;..." -DSTATELESS_LIBS="<lib1>;..."
#              [-DLEGACY_LIB=<lib>] -P checkPluginSymbols.cmake

set( FORBIDDEN_DEFINED
  udaLog udaLogLine udaSetLogLevel udaGetLogLevel udaSetLogFile udaCloseLogging
  addIdamError concatUdaError closeUdaError initUdaErrorStack udaNumErrors udaGlobalDiagnostics
  udaServerPlugin udaGetData udaProvenancePlugin getServerEnvironment initPluginList freePluginList
  udaCreatePluginInterface udaFreePluginInterface
)

set( FORBIDDEN_REFERENCED
  udaLog udaLogLine udaSetLogLevel udaGetLogLevel udaSetLogFile udaCloseLogging
  addIdamError concatUdaError closeUdaError initUdaErrorStack udaNumErrors udaGlobalDiagnostics printIdamErrorStack
)

if( APPLE )
  set( NM_DEFINED_ARGS -gU )
  set( NM_UNDEFINED_ARGS -u )
  set( DEPS_ARGS -L )
  set( PREFIX "_" )
else()
  set( NM_DEFINED_ARGS -D --defined-only )
  set( NM_UNDEFINED_ARGS -D --undefined-only )
  set( DEPS_ARGS -d )
  set( PREFIX "" )
endif()

set( FAILED FALSE )

# Fails if LIB depends on any of the named UDA libraries
function( check_dependencies LIB )
  execute_process( COMMAND ${DEPS_TOOL} ${DEPS_ARGS} ${LIB} OUTPUT_VARIABLE DEPS RESULT_VARIABLE RC )
  if( NOT RC EQUAL 0 )
    message( SEND_ERROR "Failed to read the dependencies of ${LIB}" )
    set( FAILED TRUE PARENT_SCOPE )
    return()
  endif()
  foreach( DEP ${ARGN} )
    if( DEPS MATCHES "${DEP}" )
      message( SEND_ERROR "${LIB} depends on ${DEP}" )
      set( FAILED TRUE PARENT_SCOPE )
    endif()
  endforeach()
endfunction()

foreach( LIB ${LIBS} )
  execute_process( COMMAND ${NM} ${NM_DEFINED_ARGS} ${LIB} OUTPUT_VARIABLE SYMBOLS RESULT_VARIABLE RC )
  if( NOT RC EQUAL 0 )
    message( SEND_ERROR "Failed to read symbols from ${LIB}" )
    set( FAILED TRUE )
    continue()
  endif()
  foreach( SYM ${FORBIDDEN_DEFINED} )
    if( SYMBOLS MATCHES "[ \t]${PREFIX}${SYM}\n" )
      message( SEND_ERROR "${LIB} defines ${SYM}: it must not embed the client/server logger or error-stack objects" )
      set( FAILED TRUE )
    endif()
  endforeach()
  check_dependencies( ${LIB} libuda_server )
endforeach()

foreach( LIB ${STATELESS_LIBS} )
  execute_process( COMMAND ${NM} ${NM_UNDEFINED_ARGS} ${LIB} OUTPUT_VARIABLE SYMBOLS RESULT_VARIABLE RC )
  if( NOT RC EQUAL 0 )
    message( SEND_ERROR "Failed to read symbols from ${LIB}" )
    set( FAILED TRUE )
    continue()
  endif()
  # nm -u on macOS prints bare names; GNU nm prints "U name"
  set( SYMBOLS "\n${SYMBOLS}" )
  foreach( SYM ${FORBIDDEN_REFERENCED} )
    if( SYMBOLS MATCHES "[ \t\n]${PREFIX}${SYM}(@[^\n]*)?\n" )
      message( SEND_ERROR "${LIB} references ${SYM}: report through the plugin interface or a UDA_DIAGNOSTICS context" )
      set( FAILED TRUE )
    endif()
  endforeach()
  check_dependencies( ${LIB} libuda_client )
endforeach()

if( LEGACY_LIB )
  check_dependencies( ${LEGACY_LIB} libuda_client libuda_server )
endif()

if( FAILED )
  message( FATAL_ERROR "Plugin link guard failed" )
endif()
message( STATUS "Plugin link guard passed for: ${LIBS}" )
