# =============================================================================
# Win32 reference ratchet (docs/porting/plan.md "P0 棘轮")
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/win32_ratchet.ps1
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/win32_ratchet.ps1 -Update
#
# Counts Win32 API references under src\ (src\core\ excluded) and compares the
# total with docs\porting\win32-baseline.txt:
#   total >  baseline  -> exit 1  (someone added new Win32 coupling)
#   total <= baseline  -> ok      (use -Update to tighten the baseline)
#
# It also enforces that src\core\ stays platform-free: no windows.h, no awtk.h,
# no WinMain, no BCrypt/WinHttp/... -- that is what makes the unit tests build
# on Linux/macOS at all.
#
# NOTE: keep this file ASCII-only (PowerShell 5.1 decodes UTF-8-no-BOM as GBK).
# =============================================================================
param(
    [switch]$Update
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$baselineFile = Join-Path (Join-Path $root 'docs') (Join-Path 'porting' 'win32-baseline.txt')

# Grouped by the porting plan's work packages, so a growing number can be read
# as "which package regressed" instead of just "it got worse".
$groups = [ordered]@{
  'window/tray/topmost (P4)' = @(
    'CreateWindowEx[AW]?','RegisterClassEx[AW]?','DefWindowProc[AW]?','SendMessage[AW]?',
    'PostMessage[AW]?','ShowWindow','SetWindowPos','GetWindowLong[AW]?','SetWindowLong[AW]?',
    'SetForegroundWindow','FindWindow[AW]?','EnumWindows','GetMessage[AW]?','PeekMessage[AW]?',
    'DispatchMessage[AW]?','Shell_NotifyIcon[AW]?','CreateMenu','AppendMenu[AW]?','TrackPopupMenu',
    'ClipCursor','SetProcessDPIAware','GetDC','GetForegroundWindow','GetWindowRect','GetWindowText[AW]?'
  )
  'paths/time/threads (P2)' = @(
    'CreateThread','_beginthreadex','WaitForSingleObject','CreateEvent[AW]?','CreateMutex[AW]?',
    'EnterCriticalSection','Interlocked[A-Za-z0-9]+','GetModuleFileName[AW]?','GetTempPath[AW]?',
    '_wfopen','_wstat','GetFileAttributes[AW]?','FindFirstFile[AW]?','FindNextFile[AW]?',
    'CreateDirectory[AW]?','DeleteFile[AW]?','CopyFile[AW]?','MoveFile[AW]?','GetEnvironmentVariable[AW]?',
    'SHGetFolderPath[AW]?','PathFileExists[AW]?','MultiByteToWideChar','WideCharToMultiByte',
    'StringCch[A-Za-z]+','GetCommandLine[AW]?','CommandLineToArgvW','GetACP','SetThreadLocale'
  )
  'registry/autostart (P2)' = @(
    'RegCreateKeyEx[AW]?','RegOpenKeyEx[AW]?','RegSetValueEx[AW]?','RegQueryValueEx[AW]?',
    'RegDeleteValue[AW]?','RegCloseKey'
  )
  'crypto (P3)' = @(
    'BCrypt[a-zA-Z0-9]+','BCRYPT_[A-Z0-9_]+'
  )
  'http (P3/P4)' = @(
    'WinHttp[a-zA-Z]+','WINHTTP_[A-Z0-9_]+'
  )
  'screenshot (P5)' = @(
    'BitBlt','CreateDC[AW]?','EnumDisplayMonitors','GetDIBits','CreateCompatibleBitmap',
    'CreateCompatibleDC','EnumDisplaySettings[AW]?','Gdiplus','BitmapData','Graphics'
  )
  'input/idle/lock (P6)' = @(
    'SetWindowsHookEx[AW]?','CallNextHookEx','KBDLLHOOKSTRUCT','MSLLHOOKSTRUCT',
    'GetLastInputInfo','BlockInput','SendInput','GetAsyncKeyState','GetKeyState',
    'WTSRegisterSessionNotification','SetWinEventHook','LockWorkStation','ExitWindowsEx'
  )
  'media detection (P7)' = @(
    'IPolicyConfig','ISimpleAudioSessionManager','IMMDeviceEnumerator','CoCreateInstance',
    'CoInitialize[AW]?','PdhCollectQueryData','PdhOpenQuery','PDH_[A-Z0-9_]+',
    'WbemServices','IWbem'
  )
  'misc Win32 (P8/UI)' = @(
    'MessageBox[AW]?','MessageBeep','OutputDebugString[AW]?','wsprintf[AW]?',
    'LoadImage[AW]?','HICON','HINSTANCE','HWND','HWND','HMENU','HDC','HBITMAP'
  )
}

# ---- collect sources (src/**, excluding the platform-free core layer) --------
function Get-CodeOnly([string]$path) {
  # Comments are stripped so a comment that merely *mentions* Interlocked/BCrypt
  # does not count as coupling (and cannot be used to hide growth either).
  $t = Get-Content -LiteralPath $path -Raw -Encoding UTF8
  $t = [regex]::Replace($t, '(?s)/\*.*?\*/', ' ')
  $t = [regex]::Replace($t, '(?m)//.*$', ' ')
  return $t
}

# src\core\      must stay platform-free (checked below).
# src\platform\  is the designated container for OS-specific code, so it is NOT
#                part of the ratchet total -- that number measures how much
#                Win32 is still leaking into the app layers. The *interface*
#                src\platform\platform.h must stay OS-neutral (checked below),
#                and the seam's own count is printed so growth there is visible.
# NB: separators. On Linux/macOS PowerShell FullName uses '/', so matching '\\src\\core\\'
# never matches and the exclusions silently stop working (that made the count on
# the ubuntu runner 22 higher than on Windows - the seam was being counted).
function Get-NormalizedPath([string]$p) { return $p.Replace('\', '/') }
$srcDir = Join-Path $root 'src'
$files = @(Get-ChildItem -Path $srcDir -Recurse -Include '*.c','*.h' |
           Where-Object { (Get-NormalizedPath $_.FullName) -notmatch '/src/core/' -and
                          (Get-NormalizedPath $_.FullName) -notmatch '/src/platform/' })
$platFiles = @(Get-ChildItem -Path (Join-Path $srcDir 'platform') -Recurse -Include '*.c')
$code = @{}
foreach ($f in $files) { $code[$f.FullName] = Get-CodeOnly $f.FullName }

$counts = [ordered]@{}
$total = 0
foreach ($name in $groups.Keys) {
  $pattern = '\b(' + ($groups[$name] -join '|') + ')\b'
  $sum = 0
  foreach ($k in $code.Keys) { $sum += ([regex]::Matches($code[$k], $pattern)).Count }
  $counts[$name] = $sum
  $total += $sum
}

# ---- core purity: src/core must compile without windows.h / AWTK ------------
$coreFiles = @(Get-ChildItem -Path (Join-Path (Join-Path $root 'src') 'core') -Recurse -Include '*.c','*.h')
$coreViolations = @()
foreach ($f in $coreFiles) {
  $t = Get-CodeOnly $f.FullName
  foreach ($bad in @('#\s*include\s*[<"](windows|awtk)','WinMain','__declspec','\bHWND\b','\bLONGLONG\b','\bBCrypt','\bWinHttp')) {
    if ([regex]::IsMatch($t, $bad)) { $coreViolations += ("{0}: {1}" -f $f.Name, $bad) }
  }
}

# the platform seam's own count: informational, deliberately not ratcheted
$allPattern = '\b(' + ((($groups.Values | ForEach-Object { $_ }) -join '|')) + ')\b'
$platTotal = 0
foreach ($f in $platFiles) { $platTotal += ([regex]::Matches((Get-CodeOnly $f.FullName), $allPattern)).Count }

Write-Host ''
Write-Host 'Win32 references under src\ (src\core + src\platform excluded, comments stripped):'
foreach ($name in $counts.Keys) {
  Write-Host ('  {0,-30} {1,5}' -f $name, $counts[$name])
}
Write-Host ('  {0,-30} {1,5}' -f 'TOTAL (ratcheted)', $total)
Write-Host ('  {0,-30} {1,5}' -f 'src\platform\ (the seam)', $platTotal)
Write-Host ''
$coreNames = ($coreFiles | ForEach-Object { $_.Name }) -join ' '
Write-Host ('core purity checked: {0} files: {1}' -f $coreFiles.Count, $coreNames)

# The platform *interface* is included by app code all over the place, so it has
# to stay OS-neutral: HANDLE / HWND / pthread_* / dirent in platform.h would leak
# straight back into main.c and we would be back where we started.
$ifaceDir = Join-Path $root 'src\platform'
$ifaces = @(Get-ChildItem -Path $ifaceDir -Filter '*.h' -File -ErrorAction SilentlyContinue)
if ($ifaces.Count -gt 0) {
  foreach ($h in $ifaces) {
    $t = Get-CodeOnly $h.FullName
    foreach ($bad in @('#\s*include\s*[<"](windows|awtk|unistd|dirent|pthread|winsock|mbedtls)','\bHWND\b','\bHANDLE\b','\bLONGLONG\b','__declspec','\bBCrypt','\bWinHttp','\bpthread_','\bSOCKET\b','\bmbedtls_')) {
      if ([regex]::IsMatch($t, $bad)) { $coreViolations += ("{0}: {1}" -f $h.Name, $bad) }
    }
  }
  Write-Host ('platform interface purity checked: {0} files: {1}' -f $ifaces.Count, (($ifaces | ForEach-Object { $_.Name }) -join ' '))
}

$ok = $true
if ($coreViolations.Count -gt 0) {
  $ok = $false
  Write-Host 'CORE PURITY VIOLATION - src\core must stay free of Win32/AWTK:'
  $coreViolations | ForEach-Object { Write-Host ("  $_") }
}

if ($Update) {
  ($total.ToString() + "`r`n") | Set-Content -Path $baselineFile -Encoding ASCII -NoNewline
  Write-Host "baseline updated: $baselineFile = $total"
  if (-not $ok) { exit 1 }
  exit 0
}

if (-not (Test-Path $baselineFile)) {
  Write-Host "no baseline file ($baselineFile). Run with -Update once."
  exit 1
}

$baseline = [int](Get-Content -LiteralPath $baselineFile -Raw).Trim()
Write-Host "baseline: $baseline"

if ($total -gt $baseline) {
  Write-Host "FAIL: Win32 references grew from $baseline to $total."
  Write-Host 'Porting means going down. If a new platform call is really unavoidable,'
  Write-Host 'hide it behind src\platform\... and re-tighten with -Update deliberately.'
  $ok = $false
} elseif ($total -lt $baseline) {
  Write-Host "good: down from $baseline to $baseline-$total = $($baseline-$total) removed. Re-tighten with -Update."
}

if (-not $ok) { exit 1 }
Write-Host 'OK'
