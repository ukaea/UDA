add_executable( test_manage_sockets manage_sockets.test.cpp )
target_include_directories( test_manage_sockets PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_manage_sockets PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestManageSockets COMMAND test_manage_sockets )

# CLIENT_BLOCK / SERVER_BLOCK layout across protocol versions (docs/protocol/protocol-11.md)
add_executable( test_protocol_layout protocol_layout.test.cpp )
target_include_directories( test_protocol_layout PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_protocol_layout PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestProtocolLayout COMMAND test_protocol_layout )

add_executable( test_capnp_fallback capnp_fallback.test.cpp )
target_include_directories( test_capnp_fallback PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_capnp_fallback PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestCapnpFallback COMMAND test_capnp_fallback )

add_executable( test_free_all free_all.test.cpp )
target_include_directories( test_free_all PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_free_all PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestFreeAll COMMAND test_free_all )

# udaResetProperty must clear only the named flag
add_executable( test_client_properties client_properties.test.cpp )
target_include_directories( test_client_properties PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_client_properties PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestClientProperties COMMAND test_client_properties )
