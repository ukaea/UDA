Include( FetchContent )

FetchContent_Declare(
  Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG        v3.8.0
)

# Catch2 is only ever linked into the test executables, so build it static whatever BUILD_SHARED_LIBS is. Shared, it
# is a DLL under build/_deps that a Windows test executable cannot find at run time (no rpath, not on PATH).
set( _uda_saved_build_shared_libs ${BUILD_SHARED_LIBS} )
set( BUILD_SHARED_LIBS OFF )
FetchContent_MakeAvailable( Catch2 )
set( BUILD_SHARED_LIBS ${_uda_saved_build_shared_libs} )

if( CLIENT_ONLY AND WIN32 )
  # Windows client build: only the platform independent codec test. The other suites assume POSIX sockets, the server
  # sources, or client symbols exported to the test, and have never been built there.
  add_subdirectory( common )
  return()
endif()

add_subdirectory( common )
add_subdirectory( authentication )
add_subdirectory( client )
add_subdirectory( clientserver )
add_subdirectory( plugins )
add_subdirectory( wrappers )

if( UNIX AND NOT CLIENT_ONLY )
  add_subdirectory( server )
endif()
