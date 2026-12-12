set( CPP_WRAPPER uda_cpp-static )
if( BUILD_SHARED_LIBS )
  set( CPP_WRAPPER uda_cpp-shared )
endif()

if( TARGET ${CPP_WRAPPER} )
  add_executable( test_cpp_array array.test.cpp )
  target_include_directories( test_cpp_array PRIVATE ${CMAKE_SOURCE_DIR}/source )
  target_link_libraries( test_cpp_array PRIVATE ${CPP_WRAPPER} Catch2::Catch2WithMain )
  add_test( NAME TestCppArray COMMAND test_cpp_array )
  # Under -fsanitize=undefined a misaligned load must fail the test, not just print a diagnostic.
  set_tests_properties( TestCppArray PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1" )
endif()
