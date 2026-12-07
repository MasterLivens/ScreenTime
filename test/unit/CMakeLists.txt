# =============================================================================
# Unit tests for the platform-free core layer (src/core).
#
#   cmake -S test/unit -B build/unit-tests && cmake --build build/unit-tests
#   ctest --test-dir build/unit-tests --output-on-failure
#
# Deliberately standalone: core must not pull in AWTK or windows.h, and this
# project proves it (it configures and builds with nothing but a C compiler).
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
  )
  target_include_directories(st_core_tests PRIVATE ${ST_ROOT}/src)
  if (NOT MSVC)
    target_link_libraries(st_core_tests m)
  endif()
endif()

if (MSVC)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

enable_testing()
add_test(NAME core_unit_tests COMMAND st_core_tests)
