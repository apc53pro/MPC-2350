param(
    [string]$Compiler = (Join-Path $PSScriptRoot '../../Compiler_For_NARM/narmcc.exe')
)
# Builds ALPENGLOW (programs/alpenglow) into programs/alpenglow.narm.
# --preemptive needs firmware API 1.20 or later.
# Regenerate the assets first if their tools changed (in programs/alpenglow):
#   gcc -O3 -fopenmp tools/make_terrain.c -o make_terrain -lm; ./make_terrain .
#   python tools/make_noise.py
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$compilerPath = (Resolve-Path -LiteralPath $Compiler).Path
$compilerInclude = Split-Path $compilerPath -Parent
$folder = Join-Path $PSScriptRoot 'alpenglow'
$build = New-Item -ItemType Directory -Force (Join-Path $root 'build/alpenglow')
$output = Join-Path $build.FullName 'alpenglow.narm'

# The function map is for tools/measure.py. The compiler appends to it.
$map = Join-Path $build.FullName 'alpenglow.map'
if (Test-Path -LiteralPath $map) { Remove-Item -LiteralPath $map }
$env:NARMCC_MAP = $map
try {
    & $compilerPath (Join-Path $folder 'alpenglow.tc') -I $folder -I (Join-Path $root 'sdk') -I $compilerInclude -O3 --preemptive --stack-bytes 28672 --name 'ALPENGLOW' -o $output
    if ($LASTEXITCODE -ne 0) { throw 'NARMCC failed on alpenglow' }
} finally {
    Remove-Item Env:NARMCC_MAP
}
Copy-Item -LiteralPath $output -Destination (Join-Path $PSScriptRoot 'alpenglow.narm') -Force
