########################################################################################################################
# Dependencies

if( WIN32 OR MINGW )
  find_package( XDR REQUIRED )
else()
  find_package( TIRPC QUIET )
  if( TIRPC_FOUND )
    add_definitions( -D__TIRPC__ )
  endif()
endif()

find_package( LibXml2 REQUIRED )
if ( WIN32 )
    find_package( Iconv REQUIRED )
    message( "ICONV INCLUDE DIR: ${Iconv_INCLUDE_DIR}" )
endif()

########################################################################################################################
# Sources

set( SRC_FILES
  parseIncludeFile.cpp
  struct.cpp
  structTypes.cpp
  accessors.cpp
  xdrUserDefinedData.cpp
  sizeUserDefinedData.cpp
)

include_directories(
  ${CMAKE_SOURCE_DIR}/source
  ${LIBXML2_INCLUDE_DIR}
)

if( MINGW OR WIN32 )
  include_directories( ${XDR_INCLUDE_DIR} ${Iconv_INCLUDE_DIR} )
#  add_compile_options( -Wno-error=use-after-free )
elseif( TIRPC_FOUND )
  include_directories( ${TIRPC_INCLUDE_DIR} )
endif()

########################################################################################################################
# Targets

if( NOT CLIENT_ONLY )
  add_library( structures-server-objects OBJECT ${SRC_FILES} )
  target_compile_definitions( structures-server-objects PRIVATE -DSERVERBUILD )
endif()

add_library( structures-client-objects OBJECT ${SRC_FILES} )

# Common objects built into libuda_plugins (see clientserver/CMakeLists.txt): type registration, the malloc log and the
# structured data size walk (used by countDataBlockSize64)
if( NOT CLIENT_ONLY )
  add_library( structures-common-objects OBJECT structTypes.cpp sizeUserDefinedData.cpp )
  target_compile_definitions( structures-common-objects PRIVATE UDA_COMMON_BUILD )
endif()

# The installed (public) headers, listed explicitly so that an internal header is never
# installed by accident. Not installed: sizeUserDefinedData.h.
set( INSTALL_HEADER_FILES
  accessors.h
  genStructs.h
  parseIncludeFile.h
  struct.h
  xdrUserDefinedData.h
)

install( FILES ${INSTALL_HEADER_FILES}
  DESTINATION ${UDA_INSTALL_INCLUDEDIR}/structures
  COMPONENT development
)
