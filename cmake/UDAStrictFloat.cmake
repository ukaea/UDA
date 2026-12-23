# Pin the floating point behaviour of source files whose results are part of the wire protocol.
#
# Dimension compression method 0 is defined as an unfused dim0 + i*diff and method 4 as a single-rounding fma
# (docs/protocol/protocol-11.md); both must evaluate identically on every compiler, flag set and target. Contraction of
# a*b+c into an fma, fast-math reassociation and extended precision intermediates would each change the last bit.
#
#   uda_pin_floating_point( <source file> ... )
#
# Source file properties are directory scoped: call this in every directory that compiles the file.
function( uda_pin_floating_point )
  # clang-cl has the MSVC command line but is clang: /fp:precise does not turn off contraction there, so ask clang.
  if( CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC" AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" )
    set( _options /fp:precise /clang:-ffp-contract=off /clang:-fno-fast-math )
  elseif( CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" )
    set( _options /fp:precise )
  else()
    set( _options -ffp-contract=off -fno-fast-math )
  endif()
  set_source_files_properties( ${ARGN} PROPERTIES COMPILE_OPTIONS "${_options}" )
endfunction()
