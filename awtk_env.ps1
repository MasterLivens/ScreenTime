# AWTK reference config. AWTK lives in the git submodule third_party\awtk and is
# compiled into THIS repo (out\awtk_gl, out\awtk_soft) -- nothing outside the repo.
#
# Two AWTK builds are supported and picked by $env:AWTK_BACKEND:
#   out\awtk_gl    GPU/OpenGL build            (.\build_awtk.ps1 -Backend gl)
#   out\awtk_soft  software renderer (AGGE)    (.\build_awtk.ps1 -Backend soft)
#                  works WITHOUT OpenGL.
#
# Include dirs and defines are parsed out of the chosen build's build.ninja, so the
# flags always match that awtk.dll (same ABI) -- no hand-maintained macro list.
# If parsing fails, the hardcoded GL list below is used as a fallback.
#
# IMPORTANT: this file is PURE ASCII. PowerShell 5.1 decodes BOM-less files as ANSI,
# so non-ASCII text here would be garbled and can break parsing.
#
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1

$AwtkRoot  = Join-Path $PSScriptRoot 'third_party\awtk'
$AwtkRes   = Join-Path $AwtkRoot 'res'
$SoftBuild = Join-Path $PSScriptRoot 'out\awtk_soft'
$GlBuild   = Join-Path $PSScriptRoot 'out\awtk_gl'

# Backend selection: 'gl' (default, GPU/OpenGL) or 'soft' (software renderer).
# build.ps1 / make_installer.ps1 set $env:AWTK_BACKEND before dot-sourcing this file.
$Backend = 'gl'
if ($env:AWTK_BACKEND) { $Backend = $env:AWTK_BACKEND.ToLower() }

if ($Backend -eq 'soft') {
    if (-not (Test-Path -LiteralPath (Join-Path $SoftBuild 'awtk.dll') -PathType Leaf)) {
        throw ("software AWTK build not found ({0}). Run .\build_awtk.ps1 -Backend soft first." -f $SoftBuild)
    }
    $AwtkBuild = $SoftBuild
} else {
    if (-not (Test-Path -LiteralPath (Join-Path $GlBuild 'awtk.dll') -PathType Leaf)) {
        throw ("OpenGL AWTK build not found ({0}). Run .\build_awtk.ps1 -Backend gl first." -f $GlBuild)
    }
    $AwtkBuild = $GlBuild
}
$AwtkBackend = $Backend
$AwtkLib = Join-Path $AwtkBuild 'libawtk.dll.a'

# ---------------------------------------------------------------------------
# Parse DEFINES / INCLUDES of the awtk targets out of build.ninja
# ---------------------------------------------------------------------------
# build.ninja quotes flag values: it writes -D"FOO=1\" and -I"D:/path/".
# Those stray quotes must be stripped before the values go anywhere else --
# handing them to CMake produced broken command lines ("-ID:/x///\"D:/x/\"") and
# gcc then reported "no input files".
function Get-CleanFlagValue {
    param([string]$Token, [string]$Prefix)
    $t = $Token -replace '\"', '"'
    $v = $t.Substring($Prefix.Length)
    if ($v.Length -ge 2 -and $v.StartsWith('"') -and $v.EndsWith('"')) {
        $v = $v.Substring(1, $v.Length - 2)
    }
    return $v
}

function Get-AwtkFlagsFromNinja {
    param([string]$NinjaPath)

    $defs = New-Object 'System.Collections.Generic.HashSet[string]'
    $incs = New-Object 'System.Collections.Generic.HashSet[string]'
    if (-not (Test-Path -LiteralPath $NinjaPath -PathType Leaf)) {
        return @{ Defines = @(); Includes = @() }
    }

    $lines = Get-Content -LiteralPath $NinjaPath
    for ($i = 0; $i -lt $lines.Count; $i++) {
        # CMake target dirs: CMakeFiles/awtk.dir/, CMakeFiles/awtk_base.dir/, ...
        if ($lines[$i] -notmatch '^build CMakeFiles/awtk[^/]*\.dir/') { continue }
        for ($j = $i + 1; $j -lt $lines.Count; $j++) {
            $line = $lines[$j]
            if ($line -notmatch '^\s') { break }          # end of this build block
            if ($line -match '^\s+DEFINES = (.*)$') {
                foreach ($tok in ($matches[1] -split '\s+')) {
                    if ($tok -like '-D*') {
                        $v = Get-CleanFlagValue $tok '-D'
                        if ($v) { [void]$defs.Add($v) }
                    }
                }
            }
            if ($line -match '^\s+INCLUDES = (.*)$') {
                foreach ($tok in ($matches[1] -split '\s+')) {
                    if ($tok -like '-I*') {
                        $v = Get-CleanFlagValue $tok '-I'
                        if ($v) { [void]$incs.Add($v) }
                    }
                }
            }
        }
    }
    return @{ Defines = @($defs); Includes = @($incs) }
}

$parsed = Get-AwtkFlagsFromNinja (Join-Path $AwtkBuild 'build.ninja')
$parsedOk = ($parsed.Defines.Count -gt 5) -and (($parsed.Defines -join ' ') -match 'WITH_SDL')

if ($parsedOk) {
    $AwtkIncDirs   = @($parsed.Includes)
    $AwtkDefs      = @($parsed.Defines)
    $AwtkFlagsSrc  = "build.ninja ($AwtkBackend)"
} elseif ($AwtkBackend -eq 'gl') {
    # ---- fallback: hand-maintained list for the original GL build ----
    $AwtkIncDirs = @(
        $AwtkRoot,
        "$AwtkRoot\src",
        "$AwtkRoot\src\ext_widgets",
        "$AwtkRoot\src\custom_widgets",
        "$AwtkRoot\3rd",
        "$AwtkRoot\3rd\SDL\include",
        "$AwtkRoot\3rd\glad",
        "$AwtkRoot\3rd\nanovg_plus",
        "$AwtkRoot\3rd\nanovg_plus\base",
        "$AwtkRoot\3rd\nanovg_plus\gl",
        "$AwtkRoot\3rd\SheenBidi-3.0.0\Headers",
        "$AwtkRoot\3rd\mbedtls\include",
        "$AwtkRoot\3rd\gpinyin\include",
        "$AwtkRoot\3rd\libunibreak",
        "$AwtkRoot\3rd\svgtiny\include",
        $AwtkRes,
        "$AwtkBuild\third_party\SDL2\include"
    )
    $AwtkDefs = @(
        'ENABLE_CURSOR=1','HAS_GET_TIME_US64','HAS_STDIO','HAS_STD_MALLOC','HAVE_STDIO_H','NVGP_GL3',
        'SB_CONFIG_EXPERIMENTAL_TEXT_API=1','STBTT_STATIC','STB_IMAGE_STATIC','TK_MAX_MEM_BLOCK_NR=3',
        'WITH_ANTIALIAS','WITH_ASSET_LOADER','WITH_ASSET_LOADER_ZIP','WITH_BIDI_SHEEN=1',
        'WITH_DATA_READER_WRITER=1','WITH_DESKTOP_STYLE','WITH_EVENT_RECORDER_PLAYER=1','WITH_FS_RES',
        'WITH_GPU','WITH_GPU_GL','WITH_GPU_GL3','WITH_IME_PINYIN','WITH_MAIN_LOOP_CONSOLE=1',
        'WITH_MBEDTLS=1','WITH_NANOVG_GPU','WITH_NANOVG_PLUS_GPU','WITH_OPENGL_HW_ANTIALIAS',
        'WITH_RES_TOOLS','WITH_SDL','WITH_STB_FONT','WITH_STB_IMAGE','WITH_TEXT_BIDI=1',
        'WITH_UNICODE_BREAK','WITH_VGCANVAS','WITH_VGCANVAS_LCD'
    )
    $AwtkFlagsSrc = 'hardcoded GL list'
} else {
    throw ("cannot parse AWTK defines from {0}\build.ninja. Run .\build_awtk.ps1 -Backend soft first, or use -Backend gl." -f $AwtkBuild)
}

function Get-AwtkCFlags {
    $inc = $AwtkIncDirs | ForEach-Object { '-I' + $_ }
    $def = $AwtkDefs     | ForEach-Object { '-D' + $_ }
    @($inc + $def)
}

function Get-AwtkLinkFlags {
    @("-L$AwtkBuild", '-l:libawtk.dll.a',
      '-lkernel32','-luser32','-lgdi32','-lwinspool','-lshell32','-lole32','-loleaut32',
      '-luuid','-lcomdlg32','-ladvapi32')
}

function Show-AwtkEnv {
    "AWTK build : $AwtkBuild"
    "backend    : $AwtkBackend ($AwtkFlagsSrc)"
    "flags      : $($AwtkDefs.Count) defines, $($AwtkIncDirs.Count) include dirs"
}

# ---------------------------------------------------------------------------
# Export the same resolved AWTK config to CMake (CMakeLists.txt includes it).
#
# Why: the flags must always match the awtk.dll we link against, and the only
# trustworthy source is that AWTK build's own build.ninja. Parsing stays in one
# place (this file), so the CMake path and the legacy gcc path can never drift.
#
# Called by build.ps1 before it drives CMake. Pure ASCII.
# ---------------------------------------------------------------------------
function Write-AwtkCMakeExports {
    param([string]$OutFile)

    $dir = Split-Path -Parent $OutFile
    if ($dir -and -not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }

    function Norm([string]$p) { ($p -replace '\\', '/') }
    # One quoted element per line. NOTE: "a";"b" on a single line is NOT valid
    # CMake list syntax -- CMake then keeps the quotes literally and hands
    # '-I"C:/x"' to the compiler (that broke the CMake build the first time).
    function QuoteList($items) {
        $nl = "`r`n"
        return ($nl + (($items | ForEach-Object { '  "' + (Norm $_) + '"' }) -join $nl) + $nl)
    }

    $lines = @(
        '# GENERATED by awtk_env.ps1 -- do not edit, do not commit.',
        ('set(AWTK_BACKEND "{0}")' -f $AwtkBackend),
        ('set(AWTK_FLAGS_SOURCE "{0}")' -f $AwtkFlagsSrc),
        ('set(AWTK_ROOT "{0}")'     -f (Norm $AwtkRoot)),
        ('set(AWTK_RES "{0}")'      -f (Norm $AwtkRes)),
        ('set(AWTK_BUILD "{0}")'    -f (Norm $AwtkBuild)),
        ('set(AWTK_IMPORT_LIB "{0}")' -f (Norm $AwtkLib)),
        ('set(AWTK_INCLUDE_DIRS {0})' -f (QuoteList $AwtkIncDirs)),
        ('set(AWTK_COMPILE_DEFS {0})' -f (QuoteList $AwtkDefs)),
        '# Windows libraries that AWTK itself needs (the app target links these too)',
        'set(AWTK_SYSTEM_LIBS kernel32 user32 gdi32 winspool shell32 ole32 oleaut32 uuid comdlg32 advapi32)'
    )
    ($lines -join "`r`n") | Set-Content -Path $OutFile -Encoding ASCII
    return $OutFile
}
