param(
    [string]$Compiler = (Join-Path $PSScriptRoot '../../Compiler_For_NARM/narmcc.exe')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$compilerPath = (Resolve-Path -LiteralPath $Compiler).Path
$include = Join-Path $root 'sdk'
$compilerInclude = Split-Path $compilerPath -Parent
$build = New-Item -ItemType Directory -Force (Join-Path $root 'build/narm-gpu-suite')
$programs = @(
    @{ Source = 'calc640/calc640.tc'; File = 'data/calc640.narm'; Name = 'CALC 640'; Options = @('-O3') }
    @{ Source = 'filemgr/filemgr640.tc'; File = 'data/filemgr.narm'; Name = 'FILEMGR 640'; Options = @('-O3', '--default-mode', 'background', '--stack-bytes', '16384', '--heap-bytes', '16384') }
    @{ Source = 'mmbasic-v91-source/mmbasic_v91_narm.tc'; File = 'data/mmbasic.narm'; Name = 'MMBASIC'; Options = @('-O2', '--stack-bytes', '16384') }
    @{ Source = 'narmcc_mouse_test.tc'; File = 'data/narmcc_mouse_test.narm'; Name = 'MOUSE TEST'; Options = @('-O3') }
    @{ Source = 'demo_3d_engine6/demo_3d_engine6.tc'; File = 'programs/demo_3d_engine6.narm'; Name = 'GOURAUD ICOSAHEDRON'; Options = @('-O3') }
)
foreach ($app in $programs) {
    $source = Join-Path $PSScriptRoot $app.Source
    $output = Join-Path $build.FullName (Split-Path $app.File -Leaf)
    $options = $app.Options
    & $compilerPath $source -I $include -I $compilerInclude @options --name $app.Name -o $output
    if ($LASTEXITCODE -ne 0) { throw "NARMCC failed on $($app.Source)" }
}
foreach ($app in $programs) {
    $output = Join-Path $build.FullName (Split-Path $app.File -Leaf)
    Copy-Item -LiteralPath $output -Destination (Join-Path $root $app.File) -Force
}
