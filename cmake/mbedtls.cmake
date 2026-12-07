# =============================================================================
# Vendored mbed TLS (P3b): one TLS implementation for Windows/Linux/macOS,
# statically linked. Included from the root CMakeLists.txt AND from
# test/unit/CMakeLists.txt (the CI core-tests job configures test/unit
# standalone, so it needs the same settings - one file, no drift).
#
# Provenance / pruning: third_party/mbedtls/VENDORED.md
# =============================================================================
if (TARGET st_tls)
  return()
endif()

set(ENABLE_TESTING              OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS             OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY  ON  CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY  OFF CACHE BOOL "" FORCE)
set(WARNINGS_AS_ERRORS          OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS      OFF CACHE BOOL "" FORCE)
# The vendored tree is the release tarball: generated files are already in it,
# and the generator scripts were pruned on purpose (see VENDORED.md).
set(GEN_FILES                   OFF CACHE BOOL "" FORCE)

add_subdirectory(${MBEDTLS_SRC_DIR} ${CMAKE_BINARY_DIR}/mbedtls EXCLUDE_FROM_ALL)

add_library(st_tls INTERFACE)
target_link_libraries(st_tls INTERFACE mbedtls mbedx509 mbedcrypto)
if (WIN32)
  # net_sockets.c uses winsock
  target_link_libraries(st_tls INTERFACE ws2_32 bcrypt)
endif()
