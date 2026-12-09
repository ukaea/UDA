add_executable( test_manage_sockets manage_sockets.test.cpp )
target_include_directories( test_manage_sockets PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_manage_sockets PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestManageSockets COMMAND test_manage_sockets )

add_executable( test_capnp_fallback capnp_fallback.test.cpp )
target_include_directories( test_capnp_fallback PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_capnp_fallback PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestCapnpFallback COMMAND test_capnp_fallback )
