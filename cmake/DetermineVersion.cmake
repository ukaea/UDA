# Determine the version of the current AL component, based on git describe
#
# Sets:
#   VERSION                 numeric, for project(): 2.10.1 at the tags 2.10.1, 2.10.1rc1 and 2.10.1-rc1; 2.10.1.3 three
#                           commits later
#   UDA_VERSION_PRERELEASE  rc1 at or after a release candidate tag, else empty
#   UDA_PYTHON_VERSION      PEP 440, keeps the candidate: 2.10.1rc1, and 2.10.1rc1.post3.devM three commits later (M is the
#                           commit hash as a number, so that builds of different branches do not clash). This sorts
#                           before 2.10.1rc2 and 2.10.1.

if( NOT GIT_ARCHIVE_DESCRIBE OR GIT_ARCHIVE_DESCRIBE MATCHES "^%" )
  # Exported by git archive, which wrote nothing (no tag to describe the commit) or left the placeholder (git before 2.35)
  message( FATAL_ERROR "This source archive does not record its UDA version (GIT_ARCHIVE_DESCRIBE in CMakeLists.txt is "
    "\"${GIT_ARCHIVE_DESCRIBE}\"): it was made by a git older than 2.35, or from a repository without the release tags. "
    "Use a git clone or the source archive of a release from GitHub, or write the version there, such as [[2.10.1]]." )
endif()

set( UDA_VERSION_PRERELEASE "" )

if( NOT GIT_ARCHIVE_DESCRIBE MATCHES "^.Format:%.describe" )
  # We are part of an exported tarball and git-archive set the describe content:
  set( _GIT_DESCRIBE_ERROR_CODE 0 )
  set( _GIT_DESCRIBE_OUTPUT "${GIT_ARCHIVE_DESCRIBE}" )
else()
  # Ask git for a describe:
  find_package( Git )
  if( GIT_EXECUTABLE )
  # Generate a git-describe version string from Git repository tags
    execute_process(
      COMMAND ${GIT_EXECUTABLE} describe --tags --dirty
      WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      OUTPUT_VARIABLE _GIT_DESCRIBE_OUTPUT
      RESULT_VARIABLE _GIT_DESCRIBE_ERROR_CODE
      OUTPUT_STRIP_TRAILING_WHITESPACE
    )

    # Several tags can be on the described commit (2.10.1rc2 released unchanged as 2.10.1), and git chooses by tag type
    # and date. Take the highest version instead.
    execute_process(
      COMMAND ${GIT_EXECUTABLE} describe --tags --abbrev=0
      WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      OUTPUT_VARIABLE _GIT_TAG
      ERROR_QUIET
      OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    execute_process(
      COMMAND ${GIT_EXECUTABLE} tag --points-at "${_GIT_TAG}^{commit}"
      WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      OUTPUT_VARIABLE _GIT_TAGS
      ERROR_QUIET
    )
    string( REGEX MATCHALL "[^\n]+" _GIT_TAGS "${_GIT_TAGS}" )
    set( _HIGHEST_KEY 0 )
    foreach( _TAG IN LISTS _GIT_TAGS )
      if( _TAG MATCHES "^([0-9]+[.][0-9]+[.][0-9]+)(-?rc([0-9]+))?$" )
        if( CMAKE_MATCH_2 )
          set( _KEY "${CMAKE_MATCH_1}.0.${CMAKE_MATCH_3}" )
        else()
          set( _KEY "${CMAKE_MATCH_1}.1" )
        endif()
        if( _KEY VERSION_GREATER _HIGHEST_KEY )
          set( _HIGHEST_KEY "${_KEY}" )
          set( _HIGHEST_TAG "${_TAG}" )
        endif()
      endif()
    endforeach()
    if( _HIGHEST_TAG )
      string( LENGTH "${_GIT_TAG}" _LENGTH )
      string( SUBSTRING "${_GIT_DESCRIBE_OUTPUT}" ${_LENGTH} -1 _SUFFIX )
      set( _GIT_DESCRIBE_OUTPUT "${_HIGHEST_TAG}${_SUFFIX}" )
    endif()
  endif()
endif()

# Process git describe output:
if( _GIT_DESCRIBE_OUTPUT AND NOT _GIT_DESCRIBE_ERROR_CODE )
  # Git describe should return the version (MAJOR.MINOR.PATCH) and potentially
  # a suffix "-<ncommits>-g<hash>[-dirty]"
  # Use a regex to extract all parts:
  if( _GIT_DESCRIBE_OUTPUT MATCHES "([0-9]+)[.]([0-9]+)[.]*([0-9]+)(.*)" )
    set( VERSION "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}" )
    set( _SUFFIX "${CMAKE_MATCH_4}" )
    if( _SUFFIX MATCHES "^-?(rc[0-9]+)(-[0-9]+-g[0-9a-f]+)?(-dirty)?$" )
      set( UDA_VERSION_PRERELEASE "${CMAKE_MATCH_1}" )
    endif()
    set( UDA_PYTHON_VERSION "${VERSION}${UDA_VERSION_PRERELEASE}" )
    if( _SUFFIX MATCHES "-([0-9]+)-g([0-9a-f]+)(-dirty)?$" )
      # Use ncommits as fourth version component for the CMAKE project version
      set( VERSION "${VERSION}.${CMAKE_MATCH_1}" )
      string( SUBSTRING "${CMAKE_MATCH_2}" 0 15 _HASH )    # what fits in CMake's 64-bit integers
      math( EXPR _HASH "0x${_HASH}" )
      set( UDA_PYTHON_VERSION "${UDA_PYTHON_VERSION}.post${CMAKE_MATCH_1}.dev${_HASH}" )
    endif()
  else()
    message( FATAL_ERROR "Unexpected output of git describe: '${_GIT_DESCRIBE_OUTPUT}'")
  endif()

  message( VERBOSE "Determined project version: ${VERSION} (Python: ${UDA_PYTHON_VERSION})" )
endif()

# Fallback: git not found, or git describe fails
# Set version to 0.0.0 and report a warning
if( NOT DEFINED VERSION )
  set( VERSION "0.0.0" )
  set( UDA_PYTHON_VERSION "0.0.0" )
  message( WARNING "Failed to determine VERSION from git tags. Falling back to default version '${VERSION}'" )
endif()
