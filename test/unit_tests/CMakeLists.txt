Include( FetchContent )

FetchContent_Declare(
  Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG        v3.8.0
)

FetchContent_MakeAvailable( Catch2 )

if( CLIENT_ONLY AND WIN32 )
  # Windows client build: only the platform independent codec test. The other suites assume POSIX sockets, the server
  # sources, or client symbols exported to the test, and have never been built there.
  add_subdirectory( common )
  return()
endif()

add_subdirectory( common )
add_subdirectory( authentication )
add_subdirectory( clientserver )
add_subdirectory( plugins )
add_subdirectory( wrappers )

if( UNIX AND NOT CLIENT_ONLY )
  add_subdirectory( server )
endif()
