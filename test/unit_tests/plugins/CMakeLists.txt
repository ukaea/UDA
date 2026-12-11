if( TARGET plugins-shared AND TARGET server-shared AND BUILD_SHARED_LIBS )
  add_executable( test_plugin_interface plugin_interface.test.cpp )
  target_include_directories( test_plugin_interface PRIVATE ${CMAKE_SOURCE_DIR}/source ${LIBXML2_INCLUDE_DIR} )
  target_compile_definitions( test_plugin_interface PRIVATE SERVERBUILD )
  target_link_libraries( test_plugin_interface PRIVATE Catch2::Catch2WithMain plugins-shared server-shared client-shared )
  add_test( NAME TestPluginInterface COMMAND test_plugin_interface )
endif()

if( TARGET plugins-shared AND NOT WIN32 )
  add_executable( test_downloadable_paths downloadable_paths.test.cpp )
  target_include_directories( test_downloadable_paths PRIVATE ${CMAKE_SOURCE_DIR}/source )
  target_link_libraries( test_downloadable_paths PRIVATE plugins-shared Catch2::Catch2WithMain )
  add_test( NAME TestDownloadablePaths COMMAND test_downloadable_paths )
endif()

if( TARGET plugins-shared AND NOT WIN32 )
  # The plugin-facing claim accessors (authPayloadPath and friends).
  add_executable( test_auth_payload auth_payload.test.cpp )
  target_include_directories( test_auth_payload PRIVATE ${CMAKE_SOURCE_DIR}/source )
  target_link_libraries( test_auth_payload PRIVATE plugins-shared nlohmann_json::nlohmann_json Catch2::Catch2WithMain )
  add_test( NAME TestAuthPayload COMMAND test_auth_payload )
endif()

if( TARGET plugins-shared AND TARGET client-shared AND NOT WIN32 )
  # BYTES read loop, tested directly on files (no server needed).
  add_executable( test_bytes_read bytes_read.test.cpp
    ${CMAKE_SOURCE_DIR}/source/plugins/bytes/readBytesNonOptimally.cpp
    ${CMAKE_SOURCE_DIR}/source/plugins/bytes/md5Sum.cpp )
  target_include_directories( test_bytes_read PRIVATE ${CMAKE_SOURCE_DIR}/source )
  target_link_libraries( test_bytes_read PRIVATE plugins-shared client-shared Catch2::Catch2WithMain )
  add_test( NAME TestBytesRead COMMAND test_bytes_read )
  set_tests_properties( TestBytesRead PROPERTIES TIMEOUT 60 )
endif()
