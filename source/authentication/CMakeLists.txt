if( NOT ENABLE_TLS AND NOT ENABLE_OIDC_AUTH )
  # Neither TLS nor OIDC is enabled. Define stub targets so that source/client and
  # source/server always have these target names available. They still carry
  # auth_build_info.cpp: CMake rejects an OBJECT library with no sources, and the
  # build-info predicates are meaningful (and false) in exactly this configuration.
  add_library( authentication-client-objects OBJECT auth_build_info.cpp claim_access.cpp )
  target_include_directories( authentication-client-objects PRIVATE ${CMAKE_SOURCE_DIR}/source )
  target_link_libraries( authentication-client-objects PRIVATE nlohmann_json::nlohmann_json )
  if( NOT CLIENT_ONLY )
    add_library( authentication-server-objects OBJECT auth_build_info.cpp claim_access.cpp )
    target_include_directories( authentication-server-objects PRIVATE ${CMAKE_SOURCE_DIR}/source )
    target_link_libraries( authentication-server-objects PRIVATE nlohmann_json::nlohmann_json )
  endif()
  install( FILES auth_build_info.h claim_access.h claims.h DESTINATION include/uda/authentication COMPONENT development )
  return()
endif()

if( ENABLE_TLS OR ENABLE_OIDC_AUTH )
  # 1.1.1 is the oldest release with the APIs the TLS code uses (TLS_client_method,
  # ASN1_TIME_cmp_time_t, X509_get0_notBefore). On CentOS 7 / manylinux2014 the system
  # openssl-devel is 1.0.2; use EPEL's openssl11-devel and point OPENSSL_INCLUDE_DIR,
  # OPENSSL_SSL_LIBRARY and OPENSSL_CRYPTO_LIBRARY at it.
  find_package( OpenSSL 1.1.1 REQUIRED )
endif()

if( ENABLE_OIDC_AUTH )
  find_package( CURL REQUIRED )
endif()

find_package( LibXml2 REQUIRED )

if( WIN32 OR MINGW )
  find_package( XDR REQUIRED )
else()
  find_package( TIRPC QUIET )
  if( TIRPC_FOUND )
    add_definitions( -D__TIRPC__ )
  endif()
endif()

set( HEADER_FILES
  jwt_validation.h auth_log.h oidc_config.h claim_policy.h claim_access.h claims.h
  jwks_cache.h tls_policy.h refusal_log.h http_client.h auth_build_info.h auth_session.h
  auth_error.h tls_mode.h
)

include_directories(
  ${CMAKE_SOURCE_DIR}/source
  ${LIBXML2_INCLUDE_DIR}
)
if( ENABLE_TLS OR ENABLE_OIDC_AUTH )
  include_directories( ${OPENSSL_INCLUDE_DIR} )
endif()

if( MINGW OR WIN32 )
  include_directories( ${XDR_INCLUDE_DIR} )
elseif( TIRPC_FOUND )
  include_directories( ${TIRPC_INCLUDE_DIR} )
endif()

# Client objects: TLS only (clients send tokens but do not validate them)
# claim_access is here rather than in the OIDC-only list because the plugin claim
# helpers in udaPlugin.cpp are declared unconditionally, and plugins link the client lib.
add_library( authentication-client-objects OBJECT
  udaClientSSL.cpp auth_log.cpp utils.cpp auth_build_info.cpp claim_access.cpp )
target_link_libraries( authentication-client-objects PRIVATE nlohmann_json::nlohmann_json )
if( ENABLE_TLS )
  target_link_libraries( authentication-client-objects PRIVATE OpenSSL::SSL LibXml2::LibXml2 )
endif()

if( NOT CLIENT_ONLY )
  # Server objects: TLS + OIDC — include only what is enabled
  set( SERVER_AUTH_SRCS auth_log.cpp utils.cpp refusal_log.cpp auth_build_info.cpp claim_access.cpp )
  if( ENABLE_TLS )
    list( APPEND SERVER_AUTH_SRCS udaServerSSL.cpp )
  endif()
  if( ENABLE_OIDC_AUTH )
    list( APPEND SERVER_AUTH_SRCS
      jwt_validation.cpp oidc_config.cpp claim_policy.cpp
      jwks_cache.cpp http_client.cpp auth_session.cpp )
  endif()

  add_library( authentication-server-objects OBJECT ${SERVER_AUTH_SRCS} )
  target_include_directories( authentication-server-objects PRIVATE ${CMAKE_SOURCE_DIR}/source )
  target_link_libraries( authentication-server-objects PRIVATE nlohmann_json::nlohmann_json )
  if( ENABLE_OIDC_AUTH )
    # toml++ reads the auth config file in oidc_config.cpp.
    target_link_libraries( authentication-server-objects PRIVATE jwt-cpp::jwt-cpp tomlplusplus::tomlplusplus )
  endif()
  target_compile_definitions( authentication-server-objects PRIVATE -DSERVERBUILD )
  if( ENABLE_TLS )
    target_link_libraries( authentication-server-objects PRIVATE OpenSSL::SSL LibXml2::LibXml2 )
  endif()
  if( ENABLE_OIDC_AUTH )
    target_link_libraries( authentication-server-objects PRIVATE OpenSSL::Crypto CURL::libcurl )
  endif()
endif()

install( FILES ${HEADER_FILES}
  DESTINATION include/uda/authentication
  COMPONENT development
)
