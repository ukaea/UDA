########################################################################################################################

if( ENABLE_LANDLOCK )
  enable_testing()
  add_subdirectory( landlock )
elseif( NOT WIN32 AND TARGET server-exe AND TARGET client-shared AND TARGET help_plugin )
  # Without Landlock support, a configured policy must make the server refuse to start.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME Landlock_server_plugin_disabled
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/landlock/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:help_plugin> --disabled )
    set_tests_properties( Landlock_server_plugin_disabled PROPERTIES TIMEOUT 30 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe AND TARGET client-shared AND TARGET help_plugin )
  # A registered plugin whose library fails to load must give the client an error and leave later plugins usable.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    set( LOAD_FAILURE_ARGS --missing-library )
    if( ENABLE_LANDLOCK )
      list( APPEND LOAD_FAILURE_ARGS --landlock )    # enforcement is on by default: the test grants its own paths
    endif()
    add_test( NAME Plugin_load_failure
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/landlock/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:help_plugin> ${LOAD_FAILURE_ARGS} )
    set_tests_properties( Plugin_load_failure PROPERTIES TIMEOUT 30 )
  endif()
endif()

if( NOT WIN32 )
  # install_plugin must change only the registry lines it adds or removes (fields 6-8, comments and blank lines kept).
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME InstallPlugin_registry_preserved
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/install_plugin/registry_preserve.py
      ${CMAKE_BINARY_DIR}/bin/install_plugin )
    set_tests_properties( InstallPlugin_registry_preserved PROPERTIES TIMEOUT 60 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe AND TARGET client-shared )
  # A misspelt TLS mode must be refused with or without TLS support in the build.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME TlsMode_typo_refused
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tls_switch/mode_typo.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> )
    set_tests_properties( TlsMode_typo_refused PROPERTIES TIMEOUT 120 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe AND TARGET client-shared AND TARGET testplugin_plugin )
  # A peer that stalls or dawdles in the handshake is dropped at the deadline; a slow client that makes it is served.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    set( HANDSHAKE_DEADLINE_ARGS )
    if( ENABLE_TLS )
      list( APPEND HANDSHAKE_DEADLINE_ARGS --tls )
    endif()
    if( ENABLE_OIDC_AUTH )
      list( APPEND HANDSHAKE_DEADLINE_ARGS --oidc )
      if( NOT "$ENV{LD_PRELOAD}$ENV{DYLD_INSERT_LIBRARIES}" AND NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize" )
        # Makes a name lookup stall, in the server only
        find_package( CURL REQUIRED )
        add_library( stalled_lookup SHARED handshake_deadline/stalled_lookup.c )
        target_link_libraries( stalled_lookup PRIVATE CURL::libcurl ${CMAKE_DL_LIBS} )
        add_executable( preload_child handshake_deadline/preload_child.c )
        target_link_libraries( preload_child PRIVATE ${CMAKE_DL_LIBS} )
        list( APPEND HANDSHAKE_DEADLINE_ARGS --stalled-lookup=$<TARGET_FILE:stalled_lookup>
          --preload-child=$<TARGET_FILE:preload_child> )
        if( CURL_VERSION_STRING VERSION_LESS 7.87 )
          list( APPEND HANDSHAKE_DEADLINE_ARGS --no-quick-exit )
        endif()
      endif()
    endif()
    add_test( NAME HandshakeDeadline_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/handshake_deadline/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> ${HANDSHAKE_DEADLINE_ARGS} )
    set_tests_properties( HandshakeDeadline_server_integration PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe AND TARGET client-shared AND TARGET testplugin_plugin )
  # A client that stops part of the way through a request is disconnected at the idle limit it asked for.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    set( IDLE_LIMIT_ARGS )
    if( ENABLE_TLS )
      list( APPEND IDLE_LIMIT_ARGS --tls )
    endif()
    add_test( NAME IdleLimit_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/idle_limit/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> ${IDLE_LIMIT_ARGS} )
    set_tests_properties( IdleLimit_server_integration PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe AND TARGET client-shared AND TARGET bytes_plugin )
  # $NAME in the path of a BYTES request is expanded from the server's environment; an expansion that does not fit is
  # an error, and a refusal does not name the expanded path.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME PathExpansion_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/path_expansion/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:bytes_plugin> )
    set_tests_properties( PathExpansion_server_integration PROPERTIES TIMEOUT 180 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe AND TARGET client-shared AND TARGET bytes_plugin )
  # An operation of a server-side subset that cannot be converted is an error reply, not the end of the server process
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    set( SUBSET_PARSE_SIGNALS )
    if( TARGET plugins-shared AND BUILD_SHARED_LIBS )
      # A plugin that serves signals by name, for the requests in XML
      add_library( subset_parse_signals SHARED subset_parse/signals_plugin.cpp )
      target_include_directories( subset_parse_signals PRIVATE ${CMAKE_SOURCE_DIR}/source )
      target_compile_definitions( subset_parse_signals PRIVATE SERVERBUILD UDA_PLUGIN_ABI_STAMP )
      target_link_libraries( subset_parse_signals PRIVATE plugins-shared )
      set( SUBSET_PARSE_SIGNALS $<TARGET_FILE:subset_parse_signals> )
    endif()
    add_test( NAME SubsetParse_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/subset_parse/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:bytes_plugin> $<TARGET_FILE:testplugin_plugin>
      ${SUBSET_PARSE_SIGNALS} )
    set_tests_properties( SubsetParse_server_integration PROPERTIES TIMEOUT 180 )
  endif()
endif()

if( NOT WIN32 AND ENABLE_OIDC_AUTH AND TARGET server-exe AND TARGET client-shared AND TARGET testplugin_plugin )
  # The token crosses the network once per connection, and a reconnect after the server dies attaches it again.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME AuthHandshakeToken
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/auth/handshake_token.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> )
    set_tests_properties( AuthHandshakeToken PROPERTIES TIMEOUT 180 )
    add_test( NAME AuthIdpCaBundle
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/auth/idp_ca_bundle.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> )
    set_tests_properties( AuthIdpCaBundle PROPERTIES TIMEOUT 240 )
    # Token over server-only TLS, an HTTPS issuer with a private CA, claims read by a plugin; none of the plaintext
    # overrides. Needs the openssl command line tool: without it the test reports SKIPPED (exit 77), it does not pass.
    add_test( NAME AuthE2eTls
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/auth/e2e_tls.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> )
    set_tests_properties( AuthE2eTls PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 )
  endif()
endif()

if( NOT WIN32 AND ENABLE_OIDC_AUTH AND NOT NO_MEMCACHE AND TARGET server-exe AND TARGET client-shared AND TARGET testplugin_plugin )
  # With authentication on the server must not answer one session from the cache another session filled.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  find_program( MEMCACHED_EXECUTABLE memcached )
  if( Python3_Interpreter_FOUND AND MEMCACHED_EXECUTABLE )
    enable_testing()
    add_test( NAME ServerCache_oidc_two_sessions
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/server_cache/two_sessions.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> )
    set_tests_properties( ServerCache_oidc_two_sessions PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77 )
  endif()
endif()

if( NOT WIN32 AND ENABLE_TLS AND TARGET server-exe AND TARGET client-shared AND TARGET testplugin_plugin )
  # Switching between two TLS servers from one client process must keep each request on its own server.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME TlsSwitch_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tls_switch/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> )
    set_tests_properties( TlsSwitch_server_integration PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77 )
    # A client that asked for TLS keeps using it for every connection it opens.
    add_test( NAME TlsSwitch_reconnect
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tls_switch/reconnect.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> )
    set_tests_properties( TlsSwitch_reconnect PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe AND TARGET client-shared AND TARGET testplugin_plugin )
  # A put goes to the server that was set last, and so does the next request of its thread.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME PutConnection
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tls_switch/put_connection.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> $<BOOL:${ENABLE_TLS}> )
    set_tests_properties( PutConnection PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe )
  # A client of protocol version 6 or older gets one warning that it is not supported in the server log per connection.
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME LegacyProtocol_unsupported_warning
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/legacy_protocol/connect_only.py $<TARGET_FILE:server-exe> )
    # ... and its session is the last on the connection
    add_test( NAME LegacyProtocol_session_end
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/legacy_protocol/session_end.py $<TARGET_FILE:server-exe> )
    set_tests_properties( LegacyProtocol_unsupported_warning LegacyProtocol_session_end PROPERTIES TIMEOUT 180 )
  endif()
endif()

if( NOT WIN32 AND TARGET server-exe AND TARGET client-shared AND TARGET testplugin_plugin )
  find_package( Python3 COMPONENTS Interpreter QUIET )
  if( Python3_Interpreter_FOUND )
    enable_testing()
    add_test( NAME CompressDims_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compress_dims/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> )
    # Slow builds (sanitizers, emulation) configure -DUDA_TEST_TIMEOUT_SCALE=N: the test's own waits and the CTest limit
    # (60 s, which ctest --timeout does not override) are both multiplied by it.
    set( UDA_TEST_TIMEOUT_SCALE 1 CACHE STRING "Integer multiplier for the timeouts of tests that start a server" )
    math( EXPR COMPRESS_DIMS_TEST_TIMEOUT "60 * ${UDA_TEST_TIMEOUT_SCALE}" )
    set_tests_properties( CompressDims_server_integration PROPERTIES TIMEOUT ${COMPRESS_DIMS_TEST_TIMEOUT}
      ENVIRONMENT "UDA_TEST_TIMEOUT_SCALE=${UDA_TEST_TIMEOUT_SCALE}" )
    # Same harness: a plugin error after the rank was set but before the dimensions were allocated (uda-8xg.79)
    add_test( NAME NullDims_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compress_dims/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> nulldims )
    set_tests_properties( NullDims_server_integration PROPERTIES TIMEOUT ${COMPRESS_DIMS_TEST_TIMEOUT}
      ENVIRONMENT "UDA_TEST_TIMEOUT_SCALE=${UDA_TEST_TIMEOUT_SCALE}" )
    # Same harness: an item of an original (not extended) batch request that fails without recording an error
    add_test( NAME SilentBatchFailure_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compress_dims/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> silentbatch )
    set_tests_properties( SilentBatchFailure_server_integration PROPERTIES TIMEOUT ${COMPRESS_DIMS_TEST_TIMEOUT}
      ENVIRONMENT "UDA_TEST_TIMEOUT_SCALE=${UDA_TEST_TIMEOUT_SCALE}" )
    # Same harness: an error recorded with code 0, by a plugin that returns success
    add_test( NAME ZeroCodeError_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compress_dims/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> zerocode )
    set_tests_properties( ZeroCodeError_server_integration PROPERTIES TIMEOUT ${COMPRESS_DIMS_TEST_TIMEOUT}
      ENVIRONMENT "UDA_TEST_TIMEOUT_SCALE=${UDA_TEST_TIMEOUT_SCALE}" )
    # A native long dimension with values beyond 32 bits, through the real client and server
    add_test( NAME WideDims_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compress_dims/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> widedims )
    set_tests_properties( WideDims_server_integration PROPERTIES TIMEOUT ${COMPRESS_DIMS_TEST_TIMEOUT}
      ENVIRONMENT "UDA_TEST_TIMEOUT_SCALE=${UDA_TEST_TIMEOUT_SCALE}" )
    # An error model with too many parameters fails its own request only
    add_test( NAME ErrorModel_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compress_dims/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> errormodel )
    set_tests_properties( ErrorModel_server_integration PROPERTIES TIMEOUT ${COMPRESS_DIMS_TEST_TIMEOUT}
      ENVIRONMENT "UDA_TEST_TIMEOUT_SCALE=${UDA_TEST_TIMEOUT_SCALE}" )
    # A client that asks for the metadata does not grow with each request
    add_test( NAME MetadataMemory_server_integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compress_dims/server_integration.py
      $<TARGET_FILE:server-exe> $<TARGET_FILE:client-shared> $<TARGET_FILE:testplugin_plugin> metadata )
    set_tests_properties( MetadataMemory_server_integration PROPERTIES TIMEOUT ${COMPRESS_DIMS_TEST_TIMEOUT}
      ENVIRONMENT "UDA_TEST_TIMEOUT_SCALE=${UDA_TEST_TIMEOUT_SCALE}" )
  endif()
endif()

# The wrapper tests (and the plugin tests, which are written against the C++ wrapper) need the wrapper library;
# the unit tests do not.
set( BUILD_WRAPPER_TESTS ON )
if( NO_WRAPPERS OR NO_CXX_WRAPPER )
  if( NO_WRAPPERS )
    set( WRAPPER_TESTS_REASON "NO_WRAPPERS" )
  else()
    set( WRAPPER_TESTS_REASON "NO_CXX_WRAPPER" )
  endif()
  message( WARNING "C++ wrapper not built (${WRAPPER_TESTS_REASON}) - skipping wrapper tests" )
  set( BUILD_WRAPPER_TESTS OFF )
endif()

enable_testing()

# Plugin support / plugin libraries must not embed the client or server logger and error-stack state, only plugins
# that opt in with LINK_CLIENT may depend on the client library, and none may depend on the server library
# (see cmake/checkPluginSymbols.cmake)
if( BUILD_SHARED_LIBS AND NOT WIN32 AND NOT MINGW AND TARGET plugins-shared )
  if( APPLE )
    find_program( LINK_GUARD_DEPS_TOOL otool )
  else()
    find_program( LINK_GUARD_DEPS_TOOL readelf )
  endif()
  # Every plugin built with uda_plugin() is checked: it records each plugin by whether it uses LINK_CLIENT or
  # LEGACY_API (the deprecated API in libuda_plugins_legacy, which is checked as a library that must stand alone)
  get_property( STATELESS_PLUGINS GLOBAL PROPERTY UDA_STATELESS_PLUGIN_TARGETS )
  get_property( CLIENT_PLUGINS GLOBAL PROPERTY UDA_CLIENT_PLUGIN_TARGETS )
  get_property( LEGACY_PLUGINS GLOBAL PROPERTY UDA_LEGACY_PLUGIN_TARGETS )
  set( LINK_GUARD_STATELESS_LIBS $<TARGET_FILE:plugins-shared> )
  foreach( GUARD_PLUGIN ${STATELESS_PLUGINS} )
    list( APPEND LINK_GUARD_STATELESS_LIBS $<TARGET_FILE:${GUARD_PLUGIN}> )
  endforeach()
  set( LINK_GUARD_LIBS ${LINK_GUARD_STATELESS_LIBS} )
  foreach( GUARD_PLUGIN ${CLIENT_PLUGINS} ${LEGACY_PLUGINS} )
    list( APPEND LINK_GUARD_LIBS $<TARGET_FILE:${GUARD_PLUGIN}> )
  endforeach()
  set( LINK_GUARD_LEGACY_LIB )
  if( TARGET plugins-legacy-shared )
    set( LINK_GUARD_LEGACY_LIB $<TARGET_FILE:plugins-legacy-shared> )
  endif()
  add_test( NAME plugin_link_guard
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DDEPS_TOOL=${LINK_GUARD_DEPS_TOOL} "-DLIBS=${LINK_GUARD_LIBS}"
      "-DSTATELESS_LIBS=${LINK_GUARD_STATELESS_LIBS}" "-DLEGACY_LIB=${LINK_GUARD_LEGACY_LIB}"
      -P ${CMAKE_SOURCE_DIR}/cmake/checkPluginSymbols.cmake )
endif()

find_package( Boost )
find_package( OpenSSL )
find_package( LibXml2 )

if( WIN32 OR MINGW )
  find_package( XDR REQUIRED )
  find_package( dlfcn-win32 CONFIG REQUIRED )
else()
  find_package( TIRPC QUIET )
  if( TIRPC_FOUND )
    add_definitions( -D__TIRPC__ )
  endif()
endif()

set( FAT_TESTS OFF CACHE BOOL "Build tests using fat-client" )

add_definitions( -D__USE_XOPEN2K8 )

if( NOT Boost_FOUND OR NOT OPENSSL_FOUND OR NOT LIBXML2_FOUND )
  message( WARNING "Not building tests" )
  return()
endif()

set( CACHE_LIBRARIES )
if( TARGET LibMemcached::LibMemcached )
  set( CACHE_LIBRARIES LibMemcached::LibMemcached )
endif()

include_directories(
  ${CMAKE_SOURCE_DIR}/source
  ${CMAKE_SOURCE_DIR}/source/wrappers
)

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/setup.inc.in"
  "${CMAKE_CURRENT_BINARY_DIR}/setup.inc"
  @ONLY
)

set( TESTS
  #  test_putcpp
  test_mast
)

include_directories( SYSTEM ${Boost_INCLUDE_DIR} )
include_directories( SYSTEM ${Boost_INCLUDE_DIRS} )
include_directories( SYSTEM ${LIBXML2_INCLUDE_DIR} )
include_directories( ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_CURRENT_LIST_DIR} )

link_directories( ${CMAKE_BINARY_DIR}/source/wrappers/c++ )

file( GLOB HELPER_FILES "test_helpers.*" )

# libcurl is needed only when the (fat) tests link the OIDC server code.
set( LIBRARIES )
if( ENABLE_OIDC_AUTH )
  find_package( CURL REQUIRED )
  set( LIBRARIES CURL::libcurl )
endif()
set( EXE_FLAG )
if( WIN32 OR MINGW )
  set( EXE_FLAG WIN32 )
  include_directories( ${XDR_INCLUDE_DIR} )
  set( LIBRARIES ${XDR_LIBRARIES} ws2_32 )
elseif( TIRPC_FOUND )
  include_directories( ${TIRPC_INCLUDE_DIR} )
  set( LINK_LIB ${LINK_LIB} ${TIRPC_LIBRARIES} )
endif()

if( ENABLE_CAPNP )
  set( LIBRARIES ${LIBRARIES} serialisation-static )
endif()

set( LINK_DL )
if( WIN32 )
  set( LINK_DL dlfcn-win32::dl )
else()
  set( LINK_DL dl )
endif()

set( LINK_STD )
if( ( WIN32 AND MINGW ) OR NOT WIN32 )
  set( LINK_STD stdc++ )
endif()
# Tests use std::filesystem, which GCC before 9.1 keeps in a separate library.
if( UDA_STDFS_LIBRARY )
  list( APPEND LINK_STD ${UDA_STDFS_LIBRARY} )
endif()

set( LINK_M )
if( ( WIN32 AND MINGW ) OR NOT WIN32 )
  set( LINK_M m )
endif()

macro( BUILD_TEST NAME SOURCE )
  set( LINK_PROJECT ${PROJECT_NAME}_cpp-static )
  if( BUILD_SHARED_LIBS )
    set( LINK_PROJECT ${PROJECT_NAME}_cpp-shared )
  endif()

  add_executable( ${NAME} ${EXE_FLAG} ${HELPER_FILES} ${SOURCE} )
  target_link_libraries( ${NAME} PRIVATE
    ${Boost_LIBRARIES}
    ${LINK_PROJECT}
    ${OPENSSL_LIBRARIES}
    ${LIBXML2_LIBRARIES}
    ${CACHE_LIBRARIES}
    ${LIBRARIES}
    ${LINK_STD}
  )

  add_executable( fat_${NAME} ${EXE_FLAG} ${HELPER_FILES} ${SOURCE} )
  target_link_libraries( fat_${NAME} PRIVATE
    ${Boost_LIBRARIES}
    fat${LINK_PROJECT}
    ${OPENSSL_LIBRARIES}
    ${LIBXML2_LIBRARIES}
    ${CACHE_LIBRARIES}
    ${LIBRARIES}
    ${LINK_M}
    ${LINK_DL}
    ${LINK_STD}
  )
  if( NOT WIN32 AND NOT MINGW )
    target_link_libraries( fat_${NAME} PRIVATE c )
  endif()
  target_compile_definitions( fat_${NAME} PRIVATE -DFATCLIENT )

  if( FAT_TESTS )
    add_test( ${NAME} fat_${NAME} -r junit -o ${NAME}_out.xml )
  else()
    add_test( ${NAME} ${NAME} -r junit -o ${NAME}_out.xml )
  endif()
endmacro( BUILD_TEST )

if( BUILD_WRAPPER_TESTS )
  add_subdirectory( plugins )
endif()
# add_subdirectory( imas )
add_subdirectory( unit_tests )
if( NOT CLIENT_ONLY )
  add_subdirectory( e2e/keycloak )
endif()

add_definitions( -D__USE_XOPEN2K8 )

if( BUILD_WRAPPER_TESTS )
  foreach( TEST ${TESTS} )
    BUILD_TEST( ${TEST} ${TEST}.cpp )
  endforeach()
endif()
