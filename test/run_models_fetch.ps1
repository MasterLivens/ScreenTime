# =============================================================================
# Product-path HTTP test (P3b): the REAL ModelsFetch() against tools/fakeapi.py.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File test/run_models_fetch.ps1
#   powershell ... -File test/run_models_fetch.ps1 -BuildDir build/cmake_soft
#
# Why not in ctest: ctest would have to own the fake server's lifecycle, and the
# target is Windows-only anyway (Config is WCHAR-based). The CI app job calls this.
#
# Keep this file ASCII-only (PowerShell 5.1 decodes UTF-8-no-BOM as GBK).
# =============================================================================
param(
    [string]$BuildDir = 'build/cmake_soft',
    [int]$Port = 18099
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$exe = Join-Path $BuildDir 'st_models_fetch_test.exe'
if (-not (Test-Path $exe)) {
    throw "no such exe: $exe (cmake --build $BuildDir --target st_models_fetch_test)"
}
$py = $null
foreach ($cand in @('python', 'python3', 'py')) {
    $found = Get-Command $cand -ErrorAction SilentlyContinue
    if ($found) { $py = $cand; break }
}
if (-not $py) { throw 'no python on PATH (needed for tools/fakeapi.py)' }

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$srvLog = Join-Path $env:TEMP ("fakeapi-" + $stamp + ".log")

Write-Host "== starting tools/fakeapi.py on 127.0.0.1:$Port =="
$srvArgs = @((Join-Path $root 'tools/fakeapi.py'), '--port', "$Port")
if ($py -eq 'py') { $srvArgs = @('-3') + $srvArgs }
$srv = Start-Process -FilePath $py -ArgumentList $srvArgs -RedirectStandardOutput $srvLog `
        -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 2
if ($srv.HasExited) {
    Get-Content $srvLog -Tail 20
    throw 'fakeapi.py exited immediately - is the port busy or is python broken?'
}

$exitCode = 0
try {
    # The test carries its own 1x1 PNG (test/preview/*.png are local screenshots and
    # are NOT in git, so CI cannot depend on them). Set ST_TEST_PNG to try a real shot.

    Write-Host "== running the product path (ModelsFetch + VisionAnalyze) =="
    & $exe $Port
    $exitCode = $LASTEXITCODE
    if ($exitCode -ne 0) { Write-Host "##[error]st_models_fetch_test exited with $exitCode" }

    # What the server saw is the other half of the assertion: the point is that our
    # client sends the right request, not just that it parses a response.
    Start-Sleep -Milliseconds 500
    $seen = ''
    if (Test-Path $srvLog) { $seen = Get-Content $srvLog -Raw }
    Write-Host '--- what the fake API saw ---'
    Write-Host $seen
    Write-Host '--------------------------------'
    $checks = @(
        'REQ GET /v1/models',
        'host=127.0.0.1:' + $Port,
        'auth=Bearer sk-test',
        'accept-encoding=identity',
        'conn=close',
        'POST /v1/chat/completions',
        'model=glm-4v-flash')
    foreach ($c in $checks) {
        if ($seen -notlike ('*' + $c + '*')) {
            Write-Host "##[error]the fake API never saw: $c"
            $exitCode = 1
        }
    }
} finally {
    Stop-Process -Id $srv.Id -Force -ErrorAction SilentlyContinue
}

if ($exitCode -ne 0) { throw "models fetch test failed ($exitCode)" }
Write-Host "OK: product HTTP path works against the fake API"
exit 0
