# Builds a game as a native Windows program (the PC preview player).
#   .\build_pc.ps1                          # games/hello_cube -> out/hello_cube.exe
#   .\build_pc.ps1 -Game other -Debug
#   .\build_pc.ps1 -Source x.tc -Output x.exe -Include dir1,dir2   (the editor)
#
# The game's Tiny-C compiles unchanged as C with MSVC, targeting 32-bit x86 so
# pointers, int and long are 32 bits like on the RP2350. Flags that keep the
# behavior close to NARMCC:
#   /J            plain char is unsigned (NARMCC loads char with LDRB)
#   /fp:precise   IEEE single/double, no fused multiply-add (NARMCC never fuses)
#   /FI           host/narm_host.h prelude (uint)
param(
    [string]$Game = 'hello_cube',
    [string]$Source = '',
    [string]$Output = '',
    [string[]]$Include = @(),
    [switch]$Debug
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { throw 'Visual Studio C++ tools (x86/x64) not found' }
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'

if (-not $Source) { $Source = Join-Path $root "games\$Game\$Game.tc" }
if (-not (Test-Path $Source)) { throw "No game source $Source" }
$Source = (Resolve-Path $Source).Path
$name = [IO.Path]::GetFileNameWithoutExtension($Source)
if (-not $Output) { $Output = Join-Path (New-Item -ItemType Directory -Force (Join-Path $root 'out')).FullName "$name.exe" }
$outDir = New-Item -ItemType Directory -Force (Split-Path $Output -Parent)
$Output = Join-Path $outDir.FullName (Split-Path $Output -Leaf)
$obj = New-Item -ItemType Directory -Force (Join-Path $outDir.FullName "obj-$name")

$opt = if ($Debug) { '/Od /Zi /RTC1' } else { '/O2' }
$includes = "/I`"$root\engine`" /I`"$root\host`" " + (($Include | ForEach-Object { "/I`"$_`"" }) -join ' ')
$flags = "/nologo /std:c17 $opt /J /fp:precise /W3 /wd4244 /wd4305 /D_CRT_SECURE_NO_WARNINGS " +
         "/FI`"$root\host\narm_host.h`" $includes /Fo`"$($obj.FullName)\\`" /Fe`"$Output`" /Fd`"$($obj.FullName)\\`""
$sources = "/Tc`"$Source`" `"$root\host\platform_pc.c`" `"$root\host\pc_render.c`" `"$root\host\pc_audio.c`""
$libs = '/link /SUBSYSTEM:CONSOLE user32.lib gdi32.lib opengl32.lib winmm.lib'
if ($Debug) { $libs += ' /DEBUG' }

$installer = Split-Path $vswhere -Parent
$cmd = "set `"PATH=$installer;%PATH%`" && call `"$vcvars`" x64_x86 >nul && cl $flags $sources $libs"
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw "MSVC failed on $name" }
Write-Host "Built $Output"
