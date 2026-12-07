# =============================================================================
# ScreenTime — CMake build (P1: CMake is the primary build; build.ps1 is a
# thin wrapper around it and keeps the old direct-gcc path behind -Legacy).
#
#   cmake -S . -B build/app_gl   -DST_AWTK_BACKEND=gl
#   cmake --build build/app_gl
#   ctest  --test-dir build/app_gl --output-on-failure
#
# What is where:
#   st_core            src/core/*.c  -> static lib. NO windows.h, NO AWTK.
#                      Builds on Windows / Linux / macOS (the P1 CI gate).
#   st_core_tests      test/unit     -> the unit tests, run by ctest.
#   screentime         the app (AWTK UI). Windows only until src/platform/
#                      exists — see docs/porting/plan.md.
#   screentime_launcher  launcher/launcher.c (no AWTK).
#   uipreview          dev-only UI shell (build.ps1 -Preview).
#
# AWTK flags come from the generated build/awtk-env/awtk_env.cmake, which
# awtk_env.ps1 writes by parsing the *chosen AWTK build's own build.ninja*.
# That is deliberate: hand-maintaining a macro list is how ABI mismatches and
# "it links but crashes at runtime" bugs get born.
#
# This file replaces the 1.1.0-era CMakeLists.txt, which was an "alternative path"
# pointing at an out-of-tree AWTK (D:/Work/AWTK/awtk-master) with a hand-copied
# macro list. Nothing in that file is lost: the app/awtk_probe targets live here,
# and the probe can also be built with build_probe.ps1.
# =============================================================================
cmake_minimum_required(VERSION 3.16)
project(ScreenTime C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(ST_AWTK_BACKEND "gl" CACHE STRING "which AWTK build to link against: gl | soft")
set_property(CACHE ST_AWTK_BACKEND PROPERTY STRINGS gl soft)
option(ST_BUILD_TESTS   "build the src/core unit tests"            ON)
option(ST_BUILD_APP     "build the ScreenTime app (Windows only)"  ${WIN32})
option(ST_BUILD_PREVIEW "build the UI preview shell (dev tool)"    ${WIN32})
option(ST_CLICKDEBUG "log AWTK click hit-testing (diagnostic builds only)" OFF)
option(ST_WITH_MBEDTLS  "vendor mbed TLS for portable HTTPS (P3b)"  ON)

# ---------------------------------------------------------------------------
# common compile settings
# ---------------------------------------------------------------------------
if (MSVC)
  add_compile_options(/W4 /utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

# ---------------------------------------------------------------------------
# st_core: the platform-free layer (timing policy, lock penalties, model-list
# parsing, design tokens). This is the part that must keep compiling on every
# OS; if a windows.h sneaks in here, this target stops building.
# ---------------------------------------------------------------------------
add_library(st_core STATIC
  src/core/session.c
  src/core/policy.c
  src/core/model_list.c
  src/core/tokens.c
  src/core/crypto.c
  src/core/blob.c
  src/core/http.c
)
target_include_directories(st_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
if (NOT MSVC)
  target_link_libraries(st_core m)   # tokens.c uses pow() for WCAG contrast
endif()

# ---------------------------------------------------------------------------
# st_platform: the platform seam (P2).
# src/platform/platform.h is platform-free (the ratchet checks it); exactly ONE
# implementation is compiled per OS, so "did the POSIX half even build?" is a
# CI question, not a guess -- the core-tests job links it on Linux/macOS.
# ---------------------------------------------------------------------------
if (WIN32)
  add_library(st_platform STATIC
    src/platform/win32/platform_win32.c
    src/platform/win32/window_win32.c
    src/platform/win32/shell_win32.c)
else()
  add_library(st_platform STATIC
    src/platform/posix/platform_posix.c
    src/platform/posix/window_posix.c)
endif()
target_include_directories(st_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
if (WIN32)
  # 和 app 一样按 UNICODE 编：接缝里全是显式的 W API，但 IDC_ARROW / IDI_SHIELD
  # 这类 MAKEINTRESOURCE 宏在非 UNICODE 视图下是 char*，喂给 LoadCursorW/LoadIconW 就编不过。
  target_compile_definitions(st_platform PRIVATE
    UNICODE _UNICODE _WIN32_WINNT=0x0601 _WIN32_IE=0x0600)
endif()
if (MSVC)
  target_link_libraries(st_platform PUBLIC bcrypt.lib shell32.lib ole32.lib)
elseif (WIN32)
  target_link_libraries(st_platform PUBLIC bcrypt shell32 ole32)
else()
  set(THREADS_PREFER_PTHREAD_FLAG ON)
  find_package(Threads REQUIRED)
  target_link_libraries(st_platform PUBLIC Threads::Threads)
endif()

# ---------------------------------------------------------------------------
# st_tls: vendored mbed TLS (P3b). Same include from test/unit (the CI
# core-tests job configures that directory standalone).
# ---------------------------------------------------------------------------
if (ST_WITH_MBEDTLS)
  set(MBEDTLS_SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mbedtls)
  include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/mbedtls.cmake)

  # st_net: one-shot HTTP/HTTPS transport (P3b). Portable source, one socket path
  # for http and https both -- no libcurl, no WinHTTP/SChannel fork.
  add_library(st_net STATIC src/platform/http_transport.c)
  target_include_directories(st_net PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(st_net PUBLIC st_tls st_core st_platform)
endif()

# ---------------------------------------------------------------------------
# unit tests
# ---------------------------------------------------------------------------
if (ST_BUILD_TESTS)
  enable_testing()
  add_subdirectory(test/unit)
endif()

# ---------------------------------------------------------------------------
# the application (Windows only for now)
# ---------------------------------------------------------------------------
if (ST_BUILD_APP AND NOT WIN32)
  message(WARNING
    "ST_BUILD_APP is only supported on Windows right now: src/*.c still calls "
    "Win32 directly (see tools/win32_ratchet.ps1; src/platform/ is where those calls are "
    "being moved to). Skipping the app target. See docs/porting/plan.md.")
  set(ST_BUILD_APP OFF)
endif()

function(st_configure_app_targets)
  # --- AWTK flags, generated by awtk_env.ps1 -------------------------------
  set(_env "${CMAKE_CURRENT_SOURCE_DIR}/build/awtk-env/awtk_env.cmake")
  if (NOT EXISTS "${_env}")
    message(FATAL_ERROR
      "AWTK config not generated yet (${_env}). Run .\\build_awtk.ps1 -Backend ${ST_AWTK_BACKEND} "
      "then .\\build.ps1 (build.ps1 writes that file by parsing the AWTK build's build.ninja).")
  endif()
  include("${_env}")

  if (NOT AWTK_BACKEND STREQUAL ST_AWTK_BACKEND)
    message(FATAL_ERROR
      "build/awtk-env was generated for backend '${AWTK_BACKEND}' but ST_AWTK_BACKEND=${ST_AWTK_BACKEND}. "
      "Re-run build.ps1 -Backend ${ST_AWTK_BACKEND}.")
  endif()

  set(_resRoot "${AWTK_RES}")
  set(_appDefs
    UNICODE _UNICODE
    _WIN32_WINNT=0x0601 _WIN32_IE=0x0600
    "AWTK_RES_ROOT=\"${_resRoot}\""
    ${AWTK_COMPILE_DEFS})

  set(_appLibs
    st_core
    st_platform
    "${AWTK_IMPORT_LIB}"
    gdiplus bcrypt pdh ole32
    ${AWTK_SYSTEM_LIBS})
  if (ST_WITH_MBEDTLS)
    list(APPEND _appLibs st_net)   # P3b: StHttpFetch replaced WinHTTP entirely
  endif()

  # Product-path HTTP test (P3b): the REAL ModelsFetch() against tools/fakeapi.py.
  # Not in ctest -- it needs the fake server running, so test/run_models_fetch.ps1
  # (and the CI app job) drives it. Windows-only because Config is WCHAR-based.
  if (ST_BUILD_TESTS AND ST_WITH_MBEDTLS)
    set(_httpTestSrcs
      ${CMAKE_CURRENT_SOURCE_DIR}/test/integration/models_fetch.c
      ${CMAKE_CURRENT_SOURCE_DIR}/src/config.c
      ${CMAKE_CURRENT_SOURCE_DIR}/src/crypt.c
      ${CMAKE_CURRENT_SOURCE_DIR}/src/passwd.c
      ${CMAKE_CURRENT_SOURCE_DIR}/src/models.c
      ${CMAKE_CURRENT_SOURCE_DIR}/src/vision.c
      ${CMAKE_CURRENT_SOURCE_DIR}/src/netutil.c
      ${CMAKE_CURRENT_SOURCE_DIR}/src/util.c
      ${CMAKE_CURRENT_SOURCE_DIR}/src/logger.c)
    add_executable(st_models_fetch_test ${_httpTestSrcs})
    target_include_directories(st_models_fetch_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(st_models_fetch_test PRIVATE
      UNICODE _UNICODE _WIN32_WINNT=0x0601 _WIN32_IE=0x0600)
    target_link_libraries(st_models_fetch_test PRIVATE st_core st_platform st_net)
    if (MINGW)
      target_link_options(st_models_fetch_test PRIVATE -static)
    endif()
  endif()

  file(GLOB _appSources ${CMAKE_CURRENT_SOURCE_DIR}/src/*.c)

  add_executable(screentime WIN32 ${_appSources})
  target_include_directories(screentime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${AWTK_INCLUDE_DIRS})
  target_compile_definitions(screentime PRIVATE ${_appDefs})
  if(ST_CLICKDEBUG)
  target_compile_definitions(screentime PRIVATE ST_CLICKDEBUG)
endif()

target_link_libraries(screentime PRIVATE ${_appLibs})
  if (MINGW)
    # Same as the legacy path: static MinGW runtime, awtk.dll stays dynamic.
    target_link_options(screentime PRIVATE -static)
  endif()

  # mbedTLS does not read the OS trust store, so we ship our own CA bundle next to
  # the exe (netutil.c looks for cacert.pem there).
  if (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/ca/cacert.pem)
    add_custom_command(TARGET screentime POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              ${CMAKE_CURRENT_SOURCE_DIR}/ca/cacert.pem
              $<TARGET_FILE_DIR:screentime>/cacert.pem
      VERBATIM)
  endif()

  # --- AWTK smoke probe (dev tool; kept from the old hand-written CMakeLists) --
  # build_probe.ps1 builds the same thing with direct gcc.
  if (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/awtk_probe.c)
    add_executable(awtk_probe ${CMAKE_CURRENT_SOURCE_DIR}/tools/awtk_probe.c)
    target_include_directories(awtk_probe PRIVATE ${AWTK_INCLUDE_DIRS})
    target_compile_definitions(awtk_probe PRIVATE
      "AWTK_RES_ROOT=\"${_resRoot}\"" "AWTK_ROOT=\"${AWTK_ROOT}\"" ${AWTK_COMPILE_DEFS})
    target_link_libraries(awtk_probe PRIVATE "${AWTK_IMPORT_LIB}" ${AWTK_SYSTEM_LIBS})
    if (MINGW)
      target_link_options(awtk_probe PRIVATE -static)
    endif()
  endif()

  # --- UI preview shell (dev tool: no timers / hooks / single instance) ----
  if (ST_BUILD_PREVIEW)
    set(_previewSources ${_appSources})
    list(REMOVE_ITEM _previewSources ${CMAKE_CURRENT_SOURCE_DIR}/src/main.c)
    add_executable(uipreview WIN32
      ${_previewSources}
      ${CMAKE_CURRENT_SOURCE_DIR}/tools/uipreview.c)
    target_include_directories(uipreview PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${AWTK_INCLUDE_DIRS})
    target_compile_definitions(uipreview PRIVATE ST_UI_PREVIEW ${_appDefs})
    target_link_libraries(uipreview PRIVATE ${_appLibs})
    if (MINGW)
      target_link_options(uipreview PRIVATE -static)
    endif()
  endif()
endfunction()

# ---------------------------------------------------------------------------
# launcher: probes OpenGL then starts gl\ScreenTime.exe or soft\ScreenTime.exe
# ---------------------------------------------------------------------------
function(st_configure_launcher)
  add_executable(screentime_launcher WIN32 ${CMAKE_CURRENT_SOURCE_DIR}/launcher/launcher.c)
  target_link_libraries(screentime_launcher PRIVATE opengl32 user32 shell32)
  if (MINGW)
    # launcher.c uses wWinMain, so MinGW needs -municode (see build_launcher.ps1).
    target_link_options(screentime_launcher PRIVATE -mwindows -municode -static)
  endif()
endfunction()

if (ST_BUILD_APP)
  st_configure_app_targets()
  st_configure_launcher()
endif()

message(STATUS "ScreenTime: st_core=ON tests=${ST_BUILD_TESTS} app=${ST_BUILD_APP} preview=${ST_BUILD_PREVIEW} awtk_backend=${ST_AWTK_BACKEND}")
