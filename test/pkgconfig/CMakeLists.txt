cmake_minimum_required( VERSION 3.12 )
project( uda_pkgconfig_consumer LANGUAGES CXX )

find_package( PkgConfig REQUIRED )

option( UDA_PC_STATIC "Request the static dependency closure from pkg-config (--static)" OFF )

# Returns one kind of flag (--cflags or --libs) for MODULE as a CMake list.
function( uda_pc_flags MODULE KIND OUTVAR )
  set( _ARGS ${KIND} ${MODULE} )
  if( UDA_PC_STATIC )
    list( INSERT _ARGS 0 --static )
  endif()
  execute_process(
    COMMAND ${PKG_CONFIG_EXECUTABLE} ${_ARGS}
    RESULT_VARIABLE _RESULT
    OUTPUT_VARIABLE _OUTPUT
    OUTPUT_STRIP_TRAILING_WHITESPACE
  )
  if( NOT _RESULT EQUAL 0 )
    message( FATAL_ERROR "pkg-config failed for ${MODULE}" )
  endif()
  separate_arguments( _OUTPUT UNIX_COMMAND "${_OUTPUT}" )
  set( ${OUTVAR} "${_OUTPUT}" PARENT_SCOPE )
endfunction()

# Splits pkg-config's --libs for MODULE into CMake link items, preserving pkg-config's archive order, which matters
# for static consumers. CMake would treat -L entries as raw linker strings, so they are passed to link_directories().
function( uda_pc_link_libs MODULE OUTVAR )
  uda_pc_flags( ${MODULE} --libs LIBS )
  set( LINK_LIBS )
  foreach( _FLAG IN LISTS LIBS )
    if( _FLAG MATCHES "^-L(.+)$" )
      link_directories( "${CMAKE_MATCH_1}" )
    else()
      list( APPEND LINK_LIBS "${_FLAG}" )
    endif()
  endforeach()
  set( ${OUTVAR} "${LINK_LIBS}" PARENT_SCOPE )
endfunction()

# Builds SOURCE against MODULE using only the flags pkg-config reports for it.
function( uda_pc_consumer MODULE SOURCE )
  uda_pc_flags( ${MODULE} --cflags CFLAGS )
  uda_pc_link_libs( ${MODULE} LINK_LIBS )

  string( REPLACE "-" "_" _NAME "pc_${MODULE}" )
  add_executable( ${_NAME} ${SOURCE} )
  target_compile_features( ${_NAME} PRIVATE cxx_std_17 )
  target_compile_options( ${_NAME} PRIVATE ${CFLAGS} )
  target_link_libraries( ${_NAME} PRIVATE ${LINK_LIBS} )
  add_test( NAME ${_NAME} COMMAND ${_NAME} )
endfunction()

# Builds the plugin in SOURCE as an out-of-tree plugin would: a loadable module, compiled and linked with only the
# flags pkg-config reports for MODULE. Every symbol must resolve at link time (macOS links modules that way by
# default; elsewhere --no-undefined asks for it), which is what shows the plugin's UDA dependencies are all there.
function( uda_pc_plugin MODULE NAME SOURCE )
  uda_pc_flags( ${MODULE} --cflags CFLAGS )
  uda_pc_link_libs( ${MODULE} LINK_LIBS )

  add_library( ${NAME} MODULE ${SOURCE} )
  target_compile_features( ${NAME} PRIVATE cxx_std_17 )
  target_compile_options( ${NAME} PRIVATE ${CFLAGS} )
  target_link_libraries( ${NAME} PRIVATE ${LINK_LIBS} )
  if( NOT APPLE )
    target_link_options( ${NAME} PRIVATE -Wl,--no-undefined )
  endif()
endfunction()

enable_testing()
uda_pc_consumer( uda-client ../consumer/main.cpp )
uda_pc_consumer( uda-cpp ../consumer/main_cpp.cpp )
# A plugin still written against the deprecated plugin API (addIdamError(), UDA_LOG, RAISE_PLUGIN_ERROR, ...) must keep
# building, unchanged, from uda-plugins alone until 3.0 (it is expected to compile with deprecation warnings).
uda_pc_plugin( uda-plugins pc_legacy_plugin ../../source/plugins/legacytest/legacytest_plugin.cpp )
