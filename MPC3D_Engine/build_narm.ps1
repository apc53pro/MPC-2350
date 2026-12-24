# Builds a game for the MPC-2350 with NARMCC.
#   .\build_narm.ps1                 # games/hello_cube -> out/hello_cube.narm
#   .\build_narm.ps1 -Game other     # games/other/other.tc
param(
    [string]$Game = 'hello_cube',
    [string]$Name = '',
    [string]$Compiler = (Join-Path $PSScriptRoot '..\Compiler_For_NARM\narmcc.exe'),
    [string]$Sdk = (Join-Path $PSScriptRoot '..\MPC-2350_Firmware\sdk')
)
$ErrorActionPreference = 'Stop'
# The engine is inside the firmware repository when there is no firmware folder beside it.
if (-not (Test-Path -LiteralPath $Sdk) -and -not $PSBoundParameters.ContainsKey('Sdk')) { $Sdk = Join-Path $PSScriptRoot '..\sdk' }
$compilerPath = (Resolve-Path -LiteralPath $Compiler).Path
$source = Join-Path $PSScriptRoot "games\$Game\$Game.tc"
$out = New-Item -ItemType Directory -Force (Join-Path $PSScriptRoot 'out')
$output = Join-Path $out.FullName "$Game.narm"
if (-not $Name) { $Name = $Game.ToUpper() }

& $compilerPath $source -I (Join-Path $PSScriptRoot 'engine') -I (Resolve-Path $Sdk).Path `
    -I (Split-Path $compilerPath -Parent) -O3 --name $Name --stack-bytes 16384 -o $output
if ($LASTEXITCODE -ne 0) { throw "NARMCC failed on $Game" }
