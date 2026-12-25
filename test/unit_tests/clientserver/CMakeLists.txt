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

# A cache entry stores dimensions expanded, never as compression models
add_executable( test_cache_dims cache_dims.test.cpp )
target_include_directories( test_cache_dims PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_cache_dims PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestCacheDims COMMAND test_cache_dims )

# Printing a data block whose rank is set but whose dimensions were never allocated
add_executable( test_print_structs print_structs.test.cpp )
target_include_directories( test_print_structs PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_print_structs PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestPrintStructs COMMAND test_print_structs )

# A failed cache write does not fail the request
add_executable( test_cache_write_failure cache_write_failure.test.cpp )
target_include_directories( test_cache_write_failure PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_cache_write_failure PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestCacheWriteFailure COMMAND test_cache_write_failure )

# The counts, sizes and text received from a peer are checked before they are used
add_executable( test_receive_checks receive_checks.test.cpp )
target_include_directories( test_receive_checks PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_receive_checks PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestReceiveChecks COMMAND test_receive_checks )
# Fill new storage, on macOS and with glibc, so that reading what was not received shows
set_tests_properties( TestReceiveChecks PROPERTIES ENVIRONMENT "MallocPreScribble=1;MallocScribble=1;MALLOC_PERTURB_=85" )

add_executable( test_batch_reply batch_reply.test.cpp )
target_include_directories( test_batch_reply PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_batch_reply PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestBatchReply COMMAND test_batch_reply )

# The installed client headers must stay includable from C (the java and idl wrappers are C): compile-only check
add_library( test_c_headers OBJECT c_headers.c )
target_include_directories( test_c_headers PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver ${CMAKE_BINARY_DIR}/source )
target_link_libraries( test_c_headers PRIVATE client-static )

# A write to a peer that has closed must neither raise SIGPIPE nor change the application's SIGPIPE handling.
# The cases for the client's own write (clientWriteout) are always built; the one for client2's write function only where
# client2 is (not in 2.10).
add_executable( test_sigpipe_write sigpipe_write.test.cpp )
target_include_directories( test_sigpipe_write PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_sigpipe_write PRIVATE client-static Catch2::Catch2WithMain )
if( TARGET client2-static )
  target_compile_definitions( test_sigpipe_write PRIVATE UDA_TEST_CLIENT2 )
  target_link_libraries( test_sigpipe_write PRIVATE client2-static )
endif()
add_test( NAME TestSigpipeWrite COMMAND test_sigpipe_write )

# The error stack length read from the wire is bounded by the array that holds the records
add_executable( test_server_block_errors server_block_errors.test.cpp )
target_include_directories( test_server_block_errors PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_server_block_errors PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestServerBlockErrors COMMAND test_server_block_errors )

# Server-side expansion of environment variables in a request path (makeRequestBlock.cpp)
add_executable( test_expand_environment expand_environment.test.cpp )
target_include_directories( test_expand_environment PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_expand_environment PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestExpandEnvironment COMMAND test_expand_environment )

# Replacement of the start of a path, in an array of fixed length
add_executable( test_path_replacement path_replacement.test.cpp )
target_include_directories( test_path_replacement PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_path_replacement PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestPathReplacement COMMAND test_path_replacement )

# Symbolic links in a path on the client (expand_path.cpp)
if( NOT WIN32 )
  add_executable( test_link_replacement link_replacement.test.cpp )
  target_include_directories( test_link_replacement PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
  target_link_libraries( test_link_replacement PRIVATE client-static Catch2::Catch2WithMain )
  add_test( NAME TestLinkReplacement COMMAND test_link_replacement )
endif()

# A string as long as the array it is decoded into is refused, not stored one byte past the end
add_executable( test_xdr_string_limit xdr_string_limit.test.cpp )
target_include_directories( test_xdr_string_limit PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_xdr_string_limit PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestXdrStringLimit COMMAND test_xdr_string_limit )

# Structured data received from a peer is checked before it is used
add_executable( test_structured_data_receive structured_data_receive.test.cpp )
target_include_directories( test_structured_data_receive PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_structured_data_receive PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestStructuredDataReceive COMMAND test_structured_data_receive )

# The operations of a server-side subset are converted without throwing: an unsupported or out of range one is an error
add_executable( test_parse_operation parse_operation.test.cpp )
target_include_directories( test_parse_operation PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_parse_operation PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestParseOperation COMMAND test_parse_operation )

# Text of a request that does not fit the fixed fields it is copied to is refused (makeRequestBlock.cpp)
add_executable( test_request_limits request_limits.test.cpp )
target_include_directories( test_request_limits PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_request_limits PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestRequestLimits COMMAND test_request_limits )

# A native long dimension decodes to the 32 bits that were on the wire, whatever the XDR library does with the rest
add_executable( test_dim_decode dim_decode.test.cpp )
target_include_directories( test_dim_decode PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_dim_decode PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestDimDecode COMMAND test_dim_decode )

# A native long dimension with a value beyond 32 bits is sent as the 64-bit type, through the protocol
add_executable( test_dim_wide dim_wide.test.cpp )
target_include_directories( test_dim_wide PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_dim_wide PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestDimWide COMMAND test_dim_wide )

# The dimension codec steps through every array by the width of its element (its own executable: it replaces xdr_vector)
if( NOT WIN32 )
  add_executable( test_dim_xdr_stride dim_xdr_stride.test.cpp )
  target_include_directories( test_dim_xdr_stride PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
  target_link_libraries( test_dim_xdr_stride PRIVATE client-static Catch2::Catch2WithMain )
  add_test( NAME TestDimXdrStride COMMAND test_dim_xdr_stride )
endif()

# The error model of a received reply is validated, for the signal and its dimensions
add_executable( test_error_model_reply error_model_reply.test.cpp )
target_include_directories( test_error_model_reply PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_error_model_reply PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestErrorModelReply COMMAND test_error_model_reply )

# Native long data, error and put arrays decode to the 32 bits on the wire, whatever the memory held
add_executable( test_long_decode long_decode.test.cpp )
target_include_directories( test_long_decode PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_long_decode PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestLongDecode COMMAND test_long_decode )

# Native long values that 32 bits cannot carry: sent under another type, refused from an older sender
add_executable( test_native_long native_long.test.cpp )
target_include_directories( test_native_long PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_native_long PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestNativeLong COMMAND test_native_long )

# Every field of a structure is received with its value, or known not to have been sent, and those after it are right
add_executable( test_structured_fields structured_fields.test.cpp )
target_include_directories( test_structured_fields PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_structured_fields PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestStructuredFields COMMAND test_structured_fields )

# The arguments of a function in a request, and the values that the source gives for them
add_executable( test_request_arguments request_arguments.test.cpp )
target_include_directories( test_request_arguments PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_request_arguments PRIVATE client-static Catch2::Catch2WithMain )
add_test( NAME TestRequestArguments COMMAND test_request_arguments )
