# =============================================================================
# Unit tests for the platform-free core layer (src/core) and the platform seam
# (src/platform).
#
#   cmake -S test/unit -B build/unit-tests && cmake --build build/unit-tests
#   ctest --test-dir build/unit-tests --output-on-failure
#
# Deliberately standalone: core must not pull in AWTK or windows.h, and this
# project proves it (it configures and builds with nothing but a C compiler).
# The platform tests run the *native* implementation on each OS.
# =============================================================================
cmake_minimum_required(VERSION 3.16)
project(st_core_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if (MSVC)
  add_compile_options(/W4 /utf-8)
  # model_list_test.c builds a long JSON with strcat on purpose
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

set(ST_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)

add_executable(st_core_tests
  main.c
  tinytest.c
  session_test.c
  policy_test.c
  model_list_test.c
  tokens_test.c
  crypto_test.c
  blob_test.c
  http_test.c
  platform_test.c
  window_test.c
)

# Two entry points, one source of truth:
#  - standalone (CI core-tests job: cmake -S test/unit ...)  -> compile core here
#  - from the root project (add_subdirectory)                -> reuse st_core
if (TARGET st_core)
  target_link_libraries(st_core_tests st_core)
else()
  target_sources(st_core_tests PRIVATE
    ${ST_ROOT}/src/core/session.c
    ${ST_ROOT}/src/core/policy.c
    ${ST_ROOT}/src/core/model_list.c
    ${ST_ROOT}/src/core/tokens.c
    ${ST_ROOT}/src/core/crypto.c
    ${ST_ROOT}/src/core/blob.c
    ${ST_ROOT}/src/core/http.c
  )
  target_include_directories(st_core_tests PRIVATE ${ST_ROOT}/src)
  if (NOT MSVC)
    target_link_libraries(st_core_tests m)
  endif()
endif()

# The platform layer (P2): one interface, one implementation per OS. Compiling
# and testing this on Linux/macOS is what keeps "the POSIX half" honest.
if (TARGET st_platform)
  target_link_libraries(st_core_tests st_platform)
else()
  if (WIN32)
    target_sources(st_core_tests PRIVATE ${ST_ROOT}/src/platform/win32/platform_win32.c
                   ${ST_ROOT}/src/platform/win32/window_win32.c
                   ${ST_ROOT}/src/platform/win32/shell_win32.c)
    # 接缝的 Win32 实现跟 app 一样按 UNICODE 编（IDC_ARROW/IDI_SHIELD 这类宏在
    # 非 UNICODE 视图下是 char*，喂给 LoadCursorW/LoadIconW 编不过）。
    target_compile_definitions(st_core_tests PRIVATE
      UNICODE _UNICODE _WIN32_WINNT=0x0601 _WIN32_IE=0x0600)
    if (MSVC)
      target_link_libraries(st_core_tests bcrypt.lib shell32.lib ole32.lib)
    else()
      target_link_libraries(st_core_tests bcrypt shell32 ole32)
    endif()
  else()
    target_sources(st_core_tests PRIVATE ${ST_ROOT}/src/platform/posix/platform_posix.c
                   ${ST_ROOT}/src/platform/posix/window_posix.c)
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(Threads REQUIRED)
    target_link_libraries(st_core_tests Threads::Threads)
  endif()
  target_include_directories(st_core_tests PRIVATE ${ST_ROOT}/src)
endif()

# TLS test (P3b): needs the vendored mbed TLS. Configured the same way as the
# root project via cmake/mbedtls.cmake, because this directory is also
# configured standalone by the CI core-tests job.
option(ST_WITH_MBEDTLS "link the vendored mbed TLS and run the TLS test" ON)
if (ST_WITH_MBEDTLS)
  set(MBEDTLS_SRC_DIR ${ST_ROOT}/third_party/mbedtls)
  include(${ST_ROOT}/cmake/mbedtls.cmake)
  target_sources(st_core_tests PRIVATE tls_test.c net_test.c)
  target_compile_definitions(st_core_tests PRIVATE ST_HAVE_TLS_TESTS ST_HAVE_NET_TESTS)
  target_link_libraries(st_core_tests st_tls)
  if (TARGET st_net)
    target_link_libraries(st_core_tests st_net)
  else()
    target_sources(st_core_tests PRIVATE ${ST_ROOT}/src/platform/http_transport.c)
  endif()
  # The CA bundle we ship is part of the product (mbedTLS has no trust store), so
  # a truncated/stale download should fail here, not on a user's machine.
  if (EXISTS ${ST_ROOT}/ca/cacert.pem)
    target_compile_definitions(st_core_tests PRIVATE
      ST_CA_BUNDLE_PATH="${ST_ROOT}/ca/cacert.pem")
  endif()
endif()

if (MSVC)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

enable_testing()
add_test(NAME core_unit_tests COMMAND st_core_tests)
