# =============================================================================
# Run the src/core unit tests (local Windows; Linux/macOS: test/run_unit.sh)
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File test/run_unit.ps1
#
# core has no windows.h / awtk.h, so this compiles with plain gcc and no AWTK
# dependency -- the same sources build on Linux/macOS (see run_unit.sh / CI).
#
# NOTE: the source list below duplicates test/unit/CMakeLists.txt -- adding a test
# means updating both (CI's core-tests job runs this script on all three platforms,
# so drift fails loudly instead of silently testing less).
#
# NOTE: keep this file ASCII-only. PowerShell 5.1 decodes UTF-8-no-BOM scripts
# as GBK, and a Chinese byte pair can swallow the following ASCII quote or '$'.
# =============================================================================
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$gcc = 'D:\w64devkit\bin\gcc.exe'
if (-not (Test-Path $gcc)) {
    if (Get-Command gcc -ErrorAction SilentlyContinue) {
        $gcc = (Get-Command gcc).Source
    } else {
        throw "gcc not found. Install MinGW-w64 (e.g. w64devkit)."
    }
}

$sources = @(
    'src/core/session.c',
    'src/core/policy.c',
    'src/core/model_list.c',
    'src/core/tokens.c',
    'src/core/crypto.c',
    'src/core/blob.c',
    'src/core/http.c',
    'src/platform/win32/platform_win32.c src/platform/win32/window_win32.c src/platform/win32/shell_win32.c',
    'test/unit/tinytest.c',
    'test/unit/main.c',
    'test/unit/session_test.c',
    'test/unit/policy_test.c',
    'test/unit/model_list_test.c',
    'test/unit/tokens_test.c',
    'test/unit/crypto_test.c',
    'test/unit/blob_test.c',
    'test/unit/http_test.c',
    'test/unit/platform_test.c test/unit/window_test.c'
)

New-Item -ItemType Directory -Force -Path 'out/unit' | Out-Null

# All args go into a gcc response file (one per line) so PowerShell quoting can
# never mangle them (same trick as build.ps1).
$flags = @(
    '-O1', '-g0', '-std=gnu11', '-Wall', '-Wextra',
    '-finput-charset=UTF-8', '-fexec-charset=UTF-8',
    # shell_win32.c (the Win32 seam) only compiles with these: IDC_ARROW / IDI_SHIELD
    # are char* in the non-UNICODE view, so LoadCursorW/LoadIconW reject them.
    # Keep this file ASCII-only: PowerShell 5.1 decodes UTF-8-without-BOM as GBK.
    '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0601', '-D_WIN32_IE=0x0600',
    '-I', 'src'
)
$flags += $sources
# Cheap guard for the other half of the seam: window_posix.c is pure C (no OS
# headers), so gcc on Windows can at least syntax-check it. Without this, a
# missing #include on the POSIX side only shows up after a CI round trip.
& $gcc '-fsyntax-only' '-Wall' '-Wextra' '-I' 'src' 'src/platform/posix/window_posix.c' 2>&1 |
    ForEach-Object { Write-Host $_ }
if ($LASTEXITCODE -ne 0) { Write-Host '##[error]POSIX window seam syntax check failed'; exit 1 }

$flags += @('-o', 'out/unit/st_core_tests.exe', '-lm', '-lbcrypt', '-lshell32', '-lole32')

$rsp = Join-Path $root 'out/unit/core_tests.rsp'
($flags -join "`r`n") | Set-Content -Path $rsp -Encoding ASCII -NoNewline

& $gcc ('@' + ($rsp -replace '\\', '/'))
if ($LASTEXITCODE -ne 0) { throw "unit test compile failed ($LASTEXITCODE)" }

& (Join-Path $root 'out/unit/st_core_tests.exe')
exit $LASTEXITCODE
