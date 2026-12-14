cmake_minimum_required( VERSION 3.12 )
project( uda_pkgconfig_consumer LANGUAGES CXX )

find_package( PkgConfig REQUIRED )

option( UDA_PC_STATIC "Request the static dependency closure from pkg-config (--static)" OFF )
option( UDA_PC_SHARED_ONLY "Use the pkg-config modules for shared-only consumers" OFF )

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
  # The module names no -std (a C++20 consumer must not be pushed back to C++17), so a consumer of the C++ wrapper asks
  # for the standard the module documents in its cxx_std variable, as a consumer that compiles by hand has to.
  execute_process( COMMAND ${PKG_CONFIG_EXECUTABLE} --variable=cxx_std ${MODULE}
    OUTPUT_VARIABLE _CXX_STD OUTPUT_STRIP_TRAILING_WHITESPACE )
  if( _CXX_STD )
    list( APPEND CFLAGS -std=c++${_CXX_STD} )
  endif()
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
set( PC_SUFFIX "" )
if( UDA_PC_SHARED_ONLY )
  set( PC_SUFFIX "-shared" )
endif()
uda_pc_consumer( uda-client${PC_SUFFIX} ../consumer/main.cpp )
uda_pc_consumer( uda-cpp${PC_SUFFIX} ../consumer/main_cpp.cpp )
# Client-only builds install no plugin SDK, so the plugin checks apply only when the module exists.
execute_process( COMMAND ${PKG_CONFIG_EXECUTABLE} --exists uda-plugins${PC_SUFFIX} RESULT_VARIABLE _HAS_PLUGINS )
if( _HAS_PLUGINS EQUAL 0 )
# A plugin that needs only the plugin support library, built from uda-plugins alone.
uda_pc_plugin( uda-plugins${PC_SUFFIX} pc_plugin ../plugin_consumer/plugin.cpp )
# ... which carries the plugin ABI stamp the server requires, in its own library (no stamp is emitted or checked on Windows)
if( NOT WIN32 )
  uda_pc_flags( uda-plugins${PC_SUFFIX} --cflags _ABI_CFLAGS )
  add_executable( pc_plugin_abi ../plugin_consumer/abi_check.cpp )
  target_compile_features( pc_plugin_abi PRIVATE cxx_std_17 )
  target_compile_options( pc_plugin_abi PRIVATE ${_ABI_CFLAGS} )
  target_link_libraries( pc_plugin_abi PRIVATE ${CMAKE_DL_LIBS} )
  add_dependencies( pc_plugin_abi pc_plugin )
  add_test( NAME pc_plugin_abi COMMAND pc_plugin_abi $<TARGET_FILE:pc_plugin> )
endif()
# A plugin still written against the deprecated plugin API (addIdamError(), UDA_LOG, RAISE_PLUGIN_ERROR, ...) must keep
# building, unchanged, from uda-plugins alone until 3.0 (it is expected to compile with deprecation warnings), when the
# package provides libuda_plugins_legacy.
uda_pc_flags( uda-plugins${PC_SUFFIX} --libs _PLUGIN_LIBS )
if( "${_PLUGIN_LIBS}" MATCHES "uda_plugins_legacy" )
  uda_pc_plugin( uda-plugins${PC_SUFFIX} pc_legacy_plugin ../../source/plugins/legacytest/legacytest_plugin.cpp )
endif()
endif()

# A consumer that is itself C++20 and takes its flags from pkg_check_modules() (CMake's own pkg-config interface): the
# uda-cpp module must not set -std, or it would pull the consumer back to C++17.
try_compile( _CXX20_REPORTED ${CMAKE_BINARY_DIR}/cxx20_probe SOURCES ${CMAKE_CURRENT_LIST_DIR}/cxx20_probe.cpp
  CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF )
if( NOT _CXX20_REPORTED )
  message( STATUS "pc_uda_cpp_cxx20 skipped: this compiler does not report C++20 (__cplusplus >= 202002L) when asked for it" )
endif()
if( NOT UDA_PC_STATIC AND _CXX20_REPORTED )
  pkg_check_modules( UDA_CPP_PC REQUIRED IMPORTED_TARGET uda-cpp${PC_SUFFIX} )
  add_executable( pc_uda_cpp_cxx20 cxx20.cpp )
  set_target_properties( pc_uda_cpp_cxx20 PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF )
  target_link_libraries( pc_uda_cpp_cxx20 PRIVATE PkgConfig::UDA_CPP_PC )
  add_test( NAME pc_uda_cpp_cxx20 COMMAND pc_uda_cpp_cxx20 )
endif()
