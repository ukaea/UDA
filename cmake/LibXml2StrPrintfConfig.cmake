find_package( LibXml2 QUIET )

# Sometimes xmlStrPrintf from LibXml2 takes a "char *" as the format string argument
# and sometimes it takes a "xmlChar *". This causes code to fail with -Wall and -Werror
# flags on. This check determines whether the code with the "char *" argument succeeds
# and adds definition -DLIBXML2_PRINTF_CHAR_ARG if it does.

if( LIBXML2_FOUND )
  include( CheckCSourceCompiles )
  include( CMakePushCheckState )

  file( READ ${CMAKE_SOURCE_DIR}/cmake/check_xmlstrprintf.c CHECK_XMLPRINTF_SOURCE )

  # Keep the CMAKE_REQUIRED_* settings local to this check: left set, -Werror leaks into later check_* calls
  # (for example CapnProtoConfig.cmake's libatomic check, which fails on a builtin declaration mismatch)
  cmake_push_check_state( RESET )

  if( "${CMAKE_C_COMPILER_ID}" STREQUAL "Clang" )
    set( CMAKE_REQUIRED_FLAGS "-Qunused-arguments -Wall -Werror" )
  else()
    set( CMAKE_REQUIRED_FLAGS "-Wall -Werror" )
  endif()

  set( CMAKE_REQUIRED_INCLUDES ${LIBXML2_INCLUDE_DIR} /opt/local/include )
  set( CMAKE_REQUIRED_LIBRARIES ${LIBXML2_LIBRARIES} )

  check_c_source_compiles(
    "${CHECK_XMLPRINTF_SOURCE}"
    LIBXML2_PRINTF_CHAR_ARG
  )

  cmake_pop_check_state()

  if( LIBXML2_PRINTF_CHAR_ARG )
    add_definitions( -DLIBXML2_PRINTF_CHAR_ARG )
  endif()
endif()
