param(
    [string]$Compiler = (Join-Path $PSScriptRoot '../../Compiler_For_NARM/narmcc.exe')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$compilerPath = (Resolve-Path -LiteralPath $Compiler).Path
$compilerInclude = Split-Path $compilerPath -Parent
$source = Join-Path $PSScriptRoot 'demo_3d_engine9/demo_3d_engine9_gpu.tc'
$build = New-Item -ItemType Directory -Force (Join-Path $root 'build/narm-gpu-suite')
$output = Join-Path $build.FullName 'demo_3d_engine9.narm'

& $compilerPath $source -I (Join-Path $root 'sdk') -I $compilerInclude -O3 --name '3D ENGINE 9 GPU' -o $output
if ($LASTEXITCODE -ne 0) { throw 'NARMCC failed on demo_3d_engine9' }
Copy-Item -LiteralPath $output -Destination (Join-Path $PSScriptRoot 'demo_3d_engine9.narm') -Force

