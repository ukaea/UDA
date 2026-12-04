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
