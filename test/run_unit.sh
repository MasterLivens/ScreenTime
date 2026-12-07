#!/usr/bin/env bash
# =============================================================================
# 跑 src/core 的单元测试（Linux / macOS；Windows 见 test/run_unit.ps1）
#
#   bash test/run_unit.sh
#
# CI 上用的是 CMake + ctest 版本（.github/workflows/build.yml 的 core-tests job），
# 这个脚本图的是本地一条命令就能跑。
# =============================================================================
set -euo pipefail
cd "$(dirname "$0")/.."

CC=${CC:-cc}
OUT=build/unit-tests
mkdir -p "$OUT"

"$CC" -O1 -std=gnu11 -Wall -Wextra -Isrc \
  src/core/session.c \
  src/core/policy.c \
  src/core/model_list.c \
  src/core/tokens.c \
  src/core/crypto.c \
  src/core/blob.c \
  src/core/http.c \
  src/platform/posix/platform_posix.c src/platform/posix/window_posix.c \
  test/unit/tinytest.c \
  test/unit/main.c \
  test/unit/session_test.c \
  test/unit/policy_test.c \
  test/unit/model_list_test.c \
  test/unit/tokens_test.c \
  test/unit/crypto_test.c \
  test/unit/blob_test.c \
  test/unit/http_test.c \
  test/unit/platform_test.c window_test.c \
  -o "$OUT/st_core_tests" -lm -lpthread

"$OUT/st_core_tests"
