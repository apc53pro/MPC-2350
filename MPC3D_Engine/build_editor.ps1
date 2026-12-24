# Builds the MPC3D editor: out\editor\mpc3d_editor.exe
#   .\build_editor.ps1          # release
#   .\build_editor.ps1 -Debug
#
# 32-bit x86 like the PC player, so the engine core (compiled as C with the
# same NARM-matching flags) behaves identically in the editor's scene view.
# Dear ImGui comes from ..\vendor-libraries\imgui (v1.93.0, MIT).
param([switch]$Debug)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$imgui = '..\vendor-libraries\imgui', '..\..\vendor-libraries\imgui' | ForEach-Object { Join-Path $root $_ } |
    Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $imgui) { throw 'Dear ImGui not found in ..\vendor-libraries\imgui' }
$imgui = (Resolve-Path -LiteralPath $imgui).Path

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { throw 'Visual Studio C++ tools (x86/x64) not found' }
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'

$out = New-Item -ItemType Directory -Force (Join-Path $root 'out\editor')
$obj = New-Item -ItemType Directory -Force (Join-Path $out.FullName 'obj')
$exe = Join-Path $out.FullName 'mpc3d_editor.exe'

$opt = if ($Debug) { '/Od /Zi /RTC1 /MTd' } else { '/O2 /MT' }
$common = "/nologo $opt /W3 /D_CRT_SECURE_NO_WARNINGS /Fo`"$($obj.FullName)\\`" /Fd`"$($obj.FullName)\\`" " +
          "/I`"$root\engine`" /I`"$root\host`" /I`"$root\editor`" /I`"$imgui`""
# The engine core as C, exactly as the player compiles it.
$cFlags = "$common /std:c17 /J /fp:precise /wd4244 /wd4305 /FI`"$root\host\narm_host.h`""
$cSources = @("$root\editor\edit_view.c", "$root\host\pc_render.c") | ForEach-Object { "`"$_`"" }
$cppFlags = "$common /std:c++17 /EHsc /wd4244 /wd4267 /wd4305"
$cppSources = @(
    "$root\editor\editor_main.cpp", "$root\editor\project.cpp", "$root\editor\codegen.cpp", "$root\editor\jobs.cpp",
    "$root\editor\collision_build.cpp",
    "$imgui\imgui.cpp", "$imgui\imgui_draw.cpp", "$imgui\imgui_tables.cpp", "$imgui\imgui_widgets.cpp",
    "$imgui\backends\imgui_impl_win32.cpp", "$imgui\backends\imgui_impl_opengl3.cpp") | ForEach-Object { "`"$_`"" }
$libs = 'user32.lib gdi32.lib opengl32.lib comdlg32.lib shell32.lib ole32.lib windowscodecs.lib dwmapi.lib'

$installer = Split-Path $vswhere -Parent
$steps = @(
    "cl /c $cFlags $($cSources -join ' ')",
    "cl /c $cppFlags $($cppSources -join ' ')",
    "link /nologo /OUT:`"$exe`" /SUBSYSTEM:CONSOLE $(if ($Debug) { '/DEBUG' }) `"$($obj.FullName)\*.obj`" $libs"
)
$cmd = "set `"PATH=$installer;%PATH%`" && call `"$vcvars`" x64_x86 >nul && " + ($steps -join ' && ')
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw 'Editor build failed' }
Write-Host "Built $exe"
