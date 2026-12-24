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
    ${CMAKE_SOURCE_DIR}/source/plugins/bytes/bytesPlugin.cpp
    ${CMAKE_SOURCE_DIR}/source/plugins/bytes/readBytesNonOptimally.cpp
    ${CMAKE_SOURCE_DIR}/source/plugins/bytes/md5Sum.cpp )
  target_include_directories( test_bytes_read PRIVATE ${CMAKE_SOURCE_DIR}/source ${CMAKE_BINARY_DIR}/source )
  target_compile_definitions( test_bytes_read PRIVATE UDA_PLUGIN_REGISTERED_INTERFACE_VERSION=2 )
  target_link_libraries( test_bytes_read PRIVATE plugins-shared client-shared Catch2::Catch2WithMain )
  add_test( NAME TestBytesRead COMMAND test_bytes_read )
  set_tests_properties( TestBytesRead PROPERTIES TIMEOUT 60 )
endif()

if( TARGET plugins-shared AND TARGET server-shared AND BUILD_SHARED_LIBS AND NOT WIN32 )
  # The plugin ABI: the pinned layout of the structures shared with plugins, and the server's check of a plugin's stamp.
  # Each fixture is a one-function plugin library.
  set( ABI_FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/abi" )
  # UDA_PLUGIN_NO_ABI_STAMP is defined for the whole tree: a fixture that carries the header's stamp overrides it with
  # UDA_PLUGIN_ABI_STAMP, as uda_plugin() does
  function( abi_fixture NAME SOURCE )
    cmake_parse_arguments( PARSE_ARGV 2 FIX "STAMPED" "" "DEFINITIONS;LIBRARIES" )
    add_library( abi_fixture_${NAME} SHARED abi/${SOURCE} )
    set_target_properties( abi_fixture_${NAME} PROPERTIES
      OUTPUT_NAME abi_fixture_${NAME}
      LIBRARY_OUTPUT_DIRECTORY "${ABI_FIXTURE_DIR}"
      RUNTIME_OUTPUT_DIRECTORY "${ABI_FIXTURE_DIR}" )
    if( FIX_STAMPED )
      target_compile_definitions( abi_fixture_${NAME} PRIVATE UDA_PLUGIN_ABI_STAMP )
    endif()
    target_include_directories( abi_fixture_${NAME} PRIVATE ${CMAKE_SOURCE_DIR}/source )
    target_compile_definitions( abi_fixture_${NAME} PRIVATE SERVERBUILD ${FIX_DEFINITIONS} )
    target_link_libraries( abi_fixture_${NAME} PRIVATE plugins-shared ${FIX_LIBRARIES} )
  endfunction()

  # A library that is not a plugin but carries a stamp, which the unstamped fixture depends on: its stamp is visible
  # through the plugin's dlopen() handle but is not the plugin's
  abi_fixture( dep abi_fixture_dep.cpp STAMPED )

  # auto: the header's stamp; c: the same from a C source; none: no stamp of its own, but it depends on a library that has
  # one; wrong: a stamp that is not this server's
  abi_fixture( auto abi_fixture.cpp STAMPED DEFINITIONS ABI_FIXTURE_STAMP=-1 )
  abi_fixture( c abi_fixture_c.c STAMPED )
  abi_fixture( none abi_fixture.cpp LIBRARIES abi_fixture_dep DEFINITIONS ABI_FIXTURE_STAMP=-1 ABI_FIXTURE_USE_DEP )
  abi_fixture( wrong abi_fixture.cpp DEFINITIONS ABI_FIXTURE_STAMP=1 )
  # counted: refused, and records each load (for the test that a refused plugin is not opened again)
  abi_fixture( counted abi_fixture.cpp DEFINITIONS ABI_FIXTURE_STAMP=1 ABI_FIXTURE_COUNT_LOADS )

  add_executable( test_plugin_abi plugin_abi.test.cpp )
  target_include_directories( test_plugin_abi PRIVATE ${CMAKE_SOURCE_DIR}/source ${LIBXML2_INCLUDE_DIR} )
  target_compile_definitions( test_plugin_abi PRIVATE SERVERBUILD ABI_FIXTURE_DIR="${ABI_FIXTURE_DIR}"
    ABI_FIXTURE_SUFFIX="${CMAKE_SHARED_LIBRARY_SUFFIX}" )
  target_link_libraries( test_plugin_abi PRIVATE Catch2::Catch2WithMain plugins-shared server-shared client-shared ${CMAKE_DL_LIBS} )
  add_dependencies( test_plugin_abi abi_fixture_auto abi_fixture_c abi_fixture_none abi_fixture_wrong abi_fixture_counted abi_fixture_dep )
  add_test( NAME TestPluginAbi COMMAND test_plugin_abi )
endif()

if( TARGET plugins-shared AND TARGET server-shared AND TARGET client-shared AND BUILD_SHARED_LIBS AND NOT WIN32
    AND TARGET help_plugin AND TARGET legacytest_plugin AND TARGET testplugin_plugin )
  add_executable( test_lazy_plugins lazy_plugins.test.cpp )
  target_include_directories( test_lazy_plugins PRIVATE ${CMAKE_SOURCE_DIR}/source ${LIBXML2_INCLUDE_DIR} )
  target_compile_definitions( test_lazy_plugins PRIVATE SERVERBUILD
    "HELP_PLUGIN_LIB=\"$<TARGET_FILE:help_plugin>\""
    "LEGACYTEST_PLUGIN_LIB=\"$<TARGET_FILE:legacytest_plugin>\""
    "TESTPLUGIN_PLUGIN_LIB=\"$<TARGET_FILE:testplugin_plugin>\"" )
  target_link_libraries( test_lazy_plugins PRIVATE Catch2::Catch2WithMain plugins-shared server-shared client-shared ${CMAKE_DL_LIBS} )
  add_dependencies( test_lazy_plugins help_plugin legacytest_plugin testplugin_plugin )
  add_test( NAME TestLazyPlugins COMMAND test_lazy_plugins )
  # The test skips itself under macOS AddressSanitizer (uda-r3c.52); Catch2 exits 4 when every test case is skipped.
  set_tests_properties( TestLazyPlugins PROPERTIES SKIP_RETURN_CODE 4 )
  if( TARGET plugins-legacy-shared AND NOT APPLE )
    # LEGACYTEST needs libuda_plugins_legacy, which this test does not link. On ELF the executable's DT_RUNPATH (which is
    # how it finds libuda_plugins) is not used to resolve the NEEDED libraries of a dlopen()ed plugin, and uda_plugin()
    # deliberately builds plugins with an empty install RPATH, so the plugin has no RUNPATH of its own: the loader has to
    # be told where the library is. (macOS resolves the plugin's @rpath references through the executable's rpaths.)
    # cmake_minimum_required is 3.12, which has no ENVIRONMENT_MODIFICATION (3.22), so an LD_LIBRARY_PATH already set
    # when CMake configures is kept by appending it here.
    set( _LAZY_LD_PATH "$<TARGET_FILE_DIR:plugins-legacy-shared>" )
    if( DEFINED ENV{LD_LIBRARY_PATH} AND NOT "$ENV{LD_LIBRARY_PATH}" STREQUAL "" )
      string( APPEND _LAZY_LD_PATH ":$ENV{LD_LIBRARY_PATH}" )
    endif()
    set_tests_properties( TestLazyPlugins PROPERTIES ENVIRONMENT "LD_LIBRARY_PATH=${_LAZY_LD_PATH}" )
  endif()
endif()

if( TARGET fatserver-objects AND TARGET plugins-objects AND NOT WIN32 )
  # An IDL fat-client build links these objects with -z defs; nothing else in a default build catches a loader symbol
  # the fat server objects use but do not get.
  add_test( NAME TestFatClientLoaderSymbols
    COMMAND ${CMAKE_SOURCE_DIR}/test/fat_loader_symbols.sh
      $<TARGET_OBJECTS:fatserver-objects> $<TARGET_OBJECTS:plugins-objects>
    COMMAND_EXPAND_LISTS )    # one argument per object file, not one ;-separated string
endif()
