include( UDAStrictFloat )
uda_pin_floating_point( ${CMAKE_SOURCE_DIR}/source/clientserver/compressDim.cpp )
add_executable( test_compress_dim compress_dim.test.cpp ${CMAKE_SOURCE_DIR}/source/clientserver/compressDim.cpp
  ${CMAKE_SOURCE_DIR}/source/clientserver/nativeLong.cpp )
target_include_directories( test_compress_dim PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
# compressDim.h includes udaStructs.h, which includes parseXML.h and so the libxml2 headers (not necessarily on the
# default include path: /usr/include/libxml2 on Linux).
find_package( LibXml2 REQUIRED )
target_link_libraries( test_compress_dim PRIVATE LibXml2::LibXml2 Catch2::Catch2WithMain )
add_test( NAME TestCompressDim COMMAND test_compress_dim )

if( CLIENT_ONLY AND WIN32 )
  return()    # the remaining tests need client-shared, the server sources or POSIX
endif()

add_executable( test_uda_env uda_env_options.test.cpp )
target_include_directories( test_uda_env PRIVATE ${CMAKE_SOURCE_DIR}/source )
target_link_libraries( test_uda_env PRIVATE Catch2::Catch2WithMain )
add_test( NAME TestUdaEnvOptions COMMAND test_uda_env )

add_executable( test_tls_mode tls_mode.test.cpp )
target_include_directories( test_tls_mode PRIVATE ${CMAKE_SOURCE_DIR}/source )
target_link_libraries( test_tls_mode PRIVATE Catch2::Catch2WithMain )
add_test( NAME TestTlsMode COMMAND test_tls_mode )

if( TARGET client-shared )
  add_executable( test_size_user_defined_data size_user_defined_data.test.cpp )
  target_include_directories( test_size_user_defined_data PRIVATE ${CMAKE_SOURCE_DIR}/source )
  target_link_libraries( test_size_user_defined_data PRIVATE client-shared Catch2::Catch2WithMain )
  add_test( NAME TestSizeUserDefinedData COMMAND test_size_user_defined_data )
endif()

if( TARGET client-shared )
  add_executable( test_client_compress_property client_compress_property.test.cpp )
  target_include_directories( test_client_compress_property PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
  target_link_libraries( test_client_compress_property PRIVATE client-shared Catch2::Catch2WithMain )
  add_test( NAME TestClientCompressProperty COMMAND test_client_compress_property )
endif()

if( TARGET client-shared )
  add_executable( test_server_processing server_processing.test.cpp ${CMAKE_SOURCE_DIR}/source/server/serverProcessing.cpp )
  target_include_directories( test_server_processing PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
  target_link_libraries( test_server_processing PRIVATE client-shared Catch2::Catch2WithMain )
  add_test( NAME TestServerProcessing COMMAND test_server_processing )
endif()
