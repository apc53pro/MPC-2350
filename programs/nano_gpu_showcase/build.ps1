param(
    [string]$Compiler = (Join-Path $PSScriptRoot '../../../Compiler_For_NARM/narmcc.exe')
)

$ErrorActionPreference = 'Stop'
$compilerPath = (Resolve-Path -LiteralPath $Compiler).Path
$firmware = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$output = Join-Path $PSScriptRoot 'orbital_forge.narm'

& $compilerPath (Join-Path $PSScriptRoot 'orbital_forge.tc') `
    -I (Join-Path $firmware 'sdk') -I (Split-Path $compilerPath -Parent) `
    -O3 --name 'ORBITAL FORGE' --default-mode foreground --stack-bytes 16384 -o $output
if ($LASTEXITCODE -ne 0) { throw 'NARMCC failed to build Orbital Forge' }
