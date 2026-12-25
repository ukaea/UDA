# Server unit tests. Only built on UNIX (see ../CMakeLists.txt); the weak link stub in
# server_subset.test.cpp also needs GCC/Clang.

add_executable( test_server_resources server_resources.test.cpp )
target_link_libraries( test_server_resources PRIVATE Catch2::Catch2WithMain server-shared ${LINK_LIB} )
if( CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9.1 )
  target_link_libraries( test_server_resources PRIVATE stdc++fs )
elseif( CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9.0 )
  target_link_libraries( test_server_resources PRIVATE c++fs )
endif()
add_test( NAME TestServerResources COMMAND test_server_resources )

# How a request's file format is chosen (extension, explicit format, default form); no file is opened.
add_executable( test_request_format request_format.test.cpp )
target_include_directories( test_request_format PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_request_format PRIVATE Catch2::Catch2WithMain server-shared ${LINK_LIB} )
add_test( NAME TestRequestFormat COMMAND test_request_format )

# The delimiter of a request that comes without one. The server reads its environment once: a process for each case
if( NOT WIN32 )
  add_executable( test_request_defaults request_defaults.test.cpp )
  target_include_directories( test_request_defaults PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
  target_link_libraries( test_request_defaults PRIVATE Catch2::Catch2WithMain server-shared ${LINK_LIB} )
  foreach( CASE unset set )
    add_test( NAME TestRequestDefaults_${CASE} COMMAND test_request_defaults [${CASE}] )
  endforeach()
endif()

# Reproduction tests for server-side subsetting (serverSubsetData.cpp).
# Each case is its own ctest entry so that a sanitizer abort in one does not hide the others.
add_executable( test_server_subset server_subset.test.cpp )
target_include_directories( test_server_subset PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_server_subset PRIVATE server-static client-static Catch2::Catch2WithMain )
foreach( CASE rank1_stride3 rank1_stride3_errors rank1_stride_exact rank1_negative_stride rank1_stride0
              rank2_dim0_stride1 rank2_dim1_stride1 rank2_dim0_stride3 rank2_dim1_stride3 rank2_both_stride rank2_negative_stride
              range_checks stride_large empty_slice rank3_rejected value_rank1 value_rank2 value_nearest value_errors value_unsigned value_float value_compressed missing_array short_data rotate_errors lower_errors ss_fields
              last_element count_scalar reform function_arguments empty_extreme extreme_rank1 member function_errors
    function_dimension )
  add_test( NAME ServerSubset_${CASE} COMMAND test_server_subset "[${CASE}]" )
endforeach()

# Server socket I/O callbacks (writer.cpp): short writes, EINTR, idle accounting, wake-ups
add_executable( test_server_socket_io socket_io.test.cpp )
target_include_directories( test_server_socket_io PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_server_socket_io PRIVATE server-static client-static Catch2::Catch2WithMain Threads::Threads )
add_test( NAME ServerSocketIO COMMAND test_server_socket_io )
set_tests_properties( ServerSocketIO PROPERTIES TIMEOUT 120 )

# copyUserDefinedType(List) with a type that has no image (count 0, null pointer)
add_executable( test_copy_user_defined_type copy_user_defined_type.test.cpp )
target_include_directories( test_copy_user_defined_type PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_copy_user_defined_type PRIVATE server-static client-static Catch2::Catch2WithMain )
add_test( NAME TestCopyUserDefinedType COMMAND test_copy_user_defined_type )

# serverAdoptConnection: TCP_NODELAY on the inherited connection
add_executable( test_server_adopt server_adopt.test.cpp )
target_include_directories( test_server_adopt PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_server_adopt PRIVATE server-static client-static Catch2::Catch2WithMain )
add_test( NAME TestServerAdopt COMMAND test_server_adopt )

# UDA_LANDLOCK parsing (landlock_config.cpp); the kernel-facing tests are in test/landlock and need Linux.
add_executable( test_landlock_config landlock_config.test.cpp ${CMAKE_SOURCE_DIR}/source/server/landlock_config.cpp )
target_include_directories( test_landlock_config PRIVATE ${CMAKE_SOURCE_DIR}/source )
target_link_libraries( test_landlock_config PRIVATE Catch2::Catch2WithMain )
add_test( NAME TestLandlockConfig COMMAND test_landlock_config )

# The server cache is not used when authentication is on (cache/memcache.hpp); header-only decision.
add_executable( test_cache_policy cache_policy.test.cpp )
target_include_directories( test_cache_policy PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_cache_policy PRIVATE Catch2::Catch2WithMain )
add_test( NAME TestCachePolicy COMMAND test_cache_policy )

# Corrections applied to a dimension that is already compressed (method 0 and method 4)
add_executable( test_apply_xml apply_xml.test.cpp )
target_include_directories( test_apply_xml PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_apply_xml PRIVATE server-static client-static Catch2::Catch2WithMain )
add_test( NAME TestApplyXml COMMAND test_apply_xml )

# The server's hint for a plugin built against an older UDA (header-only)
add_executable( test_old_abi_hint old_abi_hint.test.cpp )
target_include_directories( test_old_abi_hint PRIVATE ${CMAKE_SOURCE_DIR}/source )
target_link_libraries( test_old_abi_hint PRIVATE Catch2::Catch2WithMain )
add_test( NAME TestOldAbiHint COMMAND test_old_abi_hint )

# A dimension of a composite signal replaced with a dimension of another (serverGetData.cpp)
add_executable( test_composite_dim composite_dim.test.cpp )
target_include_directories( test_composite_dim PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
target_link_libraries( test_composite_dim PRIVATE server-static plugins-static client-static Catch2::Catch2WithMain )
add_test( NAME TestCompositeDim COMMAND test_composite_dim )

# Text from a client cannot break a record of the error and access logs into several lines
if( NOT WIN32 )
  add_executable( test_log_text log_text.test.cpp )
  target_include_directories( test_log_text PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_SOURCE_DIR}/source/clientserver )
  target_link_libraries( test_log_text PRIVATE server-static client-static Catch2::Catch2WithMain )
  add_test( NAME TestLogText COMMAND test_log_text )
endif()
