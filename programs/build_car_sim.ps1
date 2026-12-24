param(
    [string]$Compiler = (Join-Path $PSScriptRoot '../../Compiler_For_NARM/narmcc.exe')
)
# Builds DRIVE LAB (programs/car_sim) into programs/car_sim.narm.
# Regenerate the car model first if tools/make_car_mesh.py changed:
#   python programs/car_sim/tools/make_car_mesh.py
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$compilerPath = (Resolve-Path -LiteralPath $Compiler).Path
$compilerInclude = Split-Path $compilerPath -Parent
$source = Join-Path $PSScriptRoot 'car_sim/car_sim.tc'
$build = New-Item -ItemType Directory -Force (Join-Path $root 'build/car_sim')
$output = Join-Path $build.FullName 'car_sim.narm'

# This game already targets API 1.20. Use its hardware preemption so the
# inner loops do not need to check for a scheduler request on each tile.
& $compilerPath $source -I (Join-Path $root 'sdk') -I $compilerInclude -O3 --preemptive --name 'DRIVE LAB' -o $output
if ($LASTEXITCODE -ne 0) { throw 'NARMCC failed on car_sim' }
Copy-Item -LiteralPath $output -Destination (Join-Path $PSScriptRoot 'car_sim.narm') -Force
