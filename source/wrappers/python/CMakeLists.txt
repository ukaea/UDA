file( GLOB CYTHON_FILES pyuda/cpyuda/*.pyx )

install(
  FILES ${CYTHON_FILES} pyuda/cpyuda/uda.pxd
  DESTINATION ${UDA_INSTALL_PYTHON_SOURCE_DIR}/pyuda/cpyuda
  COMPONENT python-source
)

file( GLOB INSTALL_FILES pyuda/*.py )

install(
  FILES ${INSTALL_FILES}
  DESTINATION ${UDA_INSTALL_PYTHON_SOURCE_DIR}/pyuda
  COMPONENT python-source
)

configure_file( ${CMAKE_CURRENT_LIST_DIR}/pyuda/_version.py.in ${CMAKE_CURRENT_BINARY_DIR}/pyuda/_version.py @ONLY )
install(
  FILES ${CMAKE_CURRENT_BINARY_DIR}/pyuda/_version.py
  DESTINATION ${UDA_INSTALL_PYTHON_SOURCE_DIR}/pyuda
  COMPONENT python-source
)

if( NOT DEFINED UDA_INSTALL_PYTHON_SOURCE_DIR )
  set( UDA_INSTALL_PYTHON_SOURCE_DIR "python_installer" )
endif()
install(
  FILES examples/parallel_client_demo.py
  DESTINATION ${UDA_INSTALL_PYTHON_SOURCE_DIR}/examples
  COMPONENT python-source
)

### extra install steps for the dummy "uda" repo which will mirror "pyuda" on pypi
set( DUMMY_REPO_FILES 
    uda/README.md
    uda/pyproject.toml
    ${CMAKE_CURRENT_BINARY_DIR}/uda/setup.py
)

install(
  FILES ${CMAKE_CURRENT_LIST_DIR}/uda/uda/__init__.py
  DESTINATION ${UDA_INSTALL_PYTHON_SOURCE_DIR}/uda/uda
  COMPONENT python-source
)
configure_file( ${CMAKE_CURRENT_LIST_DIR}/uda/setup.py.in ${CMAKE_CURRENT_BINARY_DIR}/uda/setup.py @ONLY )

install(
  FILES ${DUMMY_REPO_FILES}
  DESTINATION ${UDA_INSTALL_PYTHON_SOURCE_DIR}/uda
  COMPONENT python-source
)
####

find_package( OpenSSL REQUIRED )
find_package( LibXml2 REQUIRED )
find_package( fmt REQUIRED )
find_package( TIRPC QUIET )
find_package( XDR QUIET )

find_library( STDCXX_LIBRARY_FILE stdc++ HINTS ${CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES} )
get_filename_component(STDCXX_LIB_DIR ${STDCXX_LIBRARY_FILE} DIRECTORY )

set( UDA_LIBS )
set( EXTRA_LIBS ${EXTRA_LIBS} fmt )

if( TARGET LibMemcached::LibMemcached )
  set( EXTRA_LIBS ${EXTRA_LIBS} memcached )
endif()
if( ENABLE_CAPNP )
  find_package( CapnProto REQUIRED )
  set( EXTRA_LIBS ${EXTRA_LIBS} capnp kj )
  set( UDA_LIBS ${UDA_LIBS} serialisation )
  set( CAPNP_FLAG "True" )
  if( NOT WIN32 )
    get_filename_component( CAPNP_LIB_CMAKE_DIR "${CapnProto_DIR}" DIRECTORY )
    get_filename_component( CAPNP_LIB_DIR "${CAPNP_LIB_CMAKE_DIR}" DIRECTORY )
  endif()
else()
  set( CAPNP_FLAG "False" )
endif()

if ( WIN32 )
   # assuming vcpkg...
  get_filename_component( FMT_ROOT_DIR "${fmt_CONFIG}/../../../" ABSOLUTE )
  set( FMT_INCLUDE_DIR ${FMT_ROOT_DIR}/include )
  set( FMT_LIB_DIR ${FMT_ROOT_DIR}/lib )
else()
  get_filename_component( FMT_ROOT_DIR "${fmt_CONFIG}/../../../../" ABSOLUTE )
  set( FMT_INCLUDE_DIR ${FMT_ROOT_DIR}/include )

  find_library( FMT_LIB_FILE NAMES fmt
      HINTS
      ${FMT_ROOT_DIR}
      PATH_SUFFIXES lib lib64 )
  get_filename_component( FMT_LIB_DIR ${FMT_LIB_FILE} DIRECTORY )

  get_filename_component( OPENSSL_LIB_DIR "${OPENSSL_SSL_LIBRARY}" DIRECTORY )
  get_filename_component( LIBXML_LIB_DIR "${LIBXML2_LIBRARIES}" DIRECTORY )
endif()

if( DEFINED TIRPC_INCLUDE_DIR AND NOT WIN32)
  get_filename_component( MAYBE_TIRPC "${TIRPC_INCLUDE_DIR}" NAME )
  if( MAYBE_TIRPC STREQUAL "tirpc" )
     set( TIRPC_PYUDA_INCLUDE_DIR ${TIRPC_INCLUDE_DIR} )
  else()
     set( TIRPC_PYUDA_INCLUDE_DIR ${TIRPC_INCLUDE_DIR}/tirpc )
  endif()
else()
    set( TIRPC_PYUDA_INCLUDE_DIR ${XDR_INCLUDE_DIR} )
endif()

if ( WIN32 )
  if( MINGW )
    set( UDA_PYTHON_MINGW ON )
  else()
    set( UDA_PYTHON_MINGW OFF )
  endif()
  configure_file( ${CMAKE_CURRENT_LIST_DIR}/win.setup.py.in ${CMAKE_CURRENT_BINARY_DIR}/setup.py @ONLY )
else()
  configure_file( ${CMAKE_CURRENT_LIST_DIR}/setup.py.in ${CMAKE_CURRENT_BINARY_DIR}/setup.py @ONLY )
endif()

install(
  FILES
    ${CMAKE_CURRENT_BINARY_DIR}/setup.py
    ${CMAKE_CURRENT_LIST_DIR}/pyproject.toml
    ${CMAKE_CURRENT_LIST_DIR}/README.md
  DESTINATION ${UDA_INSTALL_PYTHON_SOURCE_DIR}
  COMPONENT python-source
)
