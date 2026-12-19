file( GLOB TEST_FILES "test_*.cpp" )

set( LINK_DL )
if( WIN32 )
  set( LINK_DL dlfcn-win32::dl )
else()
  set( LINK_DL dl )
endif()

foreach( TEST_FILE ${TEST_FILES} )
  string( REGEX MATCH "test_(.*)\\.cpp" OUTVAR "${TEST_FILE}" )
  set( PLUGIN_NAME "${CMAKE_MATCH_1}" )

  if( TARGET ${PLUGIN_NAME}_plugin )
    message( "Target ${PLUGIN_NAME}_plugin exists -> building test for ${PLUGIN_NAME}" )
    BUILD_TEST( plugin_test_${PLUGIN_NAME} ${TEST_FILE} )
  else()
    message( "Target ${PLUGIN_NAME}_plugin does not exist -> skipping test for ${PLUGIN_NAME}" )
  endif()
endforeach()

if( TARGET testplugin_plugin )
  BUILD_TEST( plugin_test_cancel cancel_testplugin.cpp )
  # Needs the per-connection server set up by test/cancel/run_cancel_tests.sh: only SessionCancel_* runs it.
  set_tests_properties( plugin_test_cancel PROPERTIES DISABLED TRUE )

  # The tests that force a cancel into a get's start-up use client-internal hooks, which the shared libraries do not
  # export: this build of the same source links the static client library. Run by run_cancel_tests.sh with plugin_test_cancel.
  add_executable( plugin_test_cancel_hook ${EXE_FLAG} ${HELPER_FILES} cancel_testplugin.cpp )
  target_compile_definitions( plugin_test_cancel_hook PRIVATE UDA_CANCEL_HOOK_TESTS )
  target_link_libraries( plugin_test_cancel_hook PRIVATE
    ${Boost_LIBRARIES}
    ${PROJECT_NAME}_cpp-static
    ${OPENSSL_LIBRARIES}
    ${LIBXML2_LIBRARIES}
    ${CACHE_LIBRARIES}
    ${LIBRARIES}
    ${LINK_STD}
  )

  BUILD_TEST( plugin_test_token token_testplugin.cpp )
  # Needs the TLS server and UDA_AUTH_TOKEN set up by test/auth/run_token_discard_test.sh: only AuthTokenNotKept runs it.
  set_tests_properties( plugin_test_token PROPERTIES DISABLED TRUE )

  # Server-side session abort: runs the server per connection (inetd style) and checks exit statuses.
  find_package( Python3 COMPONENTS Interpreter )
  if( NOT WIN32 AND Python3_FOUND AND TARGET server-exe )
    add_test( NAME SessionCancel_plain COMMAND ${CMAKE_SOURCE_DIR}/test/cancel/run_cancel_tests.sh ${CMAKE_BINARY_DIR} )
    set_tests_properties( SessionCancel_plain PROPERTIES TIMEOUT 400 )
    if( ENABLE_TLS )
      add_test( NAME AuthTokenNotKept COMMAND ${CMAKE_SOURCE_DIR}/test/auth/run_token_discard_test.sh ${CMAKE_BINARY_DIR} )
      set_tests_properties( AuthTokenNotKept PROPERTIES TIMEOUT 120 )
      add_test( NAME SessionCancel_tls COMMAND ${CMAKE_SOURCE_DIR}/test/cancel/run_cancel_tests.sh ${CMAKE_BINARY_DIR} --tls )
      set_tests_properties( SessionCancel_tls PROPERTIES TIMEOUT 400 )
    endif()
  endif()
endif()

# A library that writes to stdout when loaded, loaded lazily by a server run per connection with the socket as stdout
if( TARGET ctortest_plugin AND TARGET help_plugin )
  find_package( Python3 COMPONENTS Interpreter )
  if( NOT WIN32 AND Python3_FOUND AND TARGET server-exe )
    add_test( NAME LazyCtorOutput COMMAND ${CMAKE_SOURCE_DIR}/test/lazy/run_lazy_ctor_test.sh ${CMAKE_BINARY_DIR} )
    set_tests_properties( LazyCtorOutput PROPERTIES TIMEOUT 120 )
  endif()
endif()

#add_executable( cpp_testplugin ${EXE_FLAG} ${HELPER_FILES} test2_testplugin.cpp )
#target_include_directories( cpp_testplugin PRIVATE
#  ${LIBXML2_INCLUDE_DIR}
#)
#target_link_libraries( cpp_testplugin PRIVATE
#  ${Boost_LIBRARIES}
#  client2-shared
#  ${OPENSSL_LIBRARIES}
#  ${LIBXML2_LIBRARIES}
#  ${CACHE_LIBRARIES}
#  ${LIBRARIES}
#  ${LINK_M}
#  ${LINK_DL}
#  ${LINK_STD}
#)
#if( NOT WIN32 AND NOT MINGW )
#  target_link_libraries( cpp_testplugin PRIVATE c )
#endif()
#
#set_target_properties( cpp_testplugin
#  PROPERTIES
#  OUTPUT_NAME cpp_testplugin
#)
#
#if( WIN32 )
#  set_target_properties( cpp_testplugin
#    PROPERTIES
#    COMPILE_FLAGS -DNOIMPLIB
#  )
#endif()