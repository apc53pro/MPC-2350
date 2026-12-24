# Run once after cloning this repository:
#   .\link_toolchain.ps1
# The build scripts and tests look for Compiler_For_NARM and MPC3D_Engine
# beside this folder. This links them there (directory junctions, no
# administrator rights). Folders that already exist are left alone.
$ErrorActionPreference = 'Stop'
foreach ($name in 'Compiler_For_NARM', 'MPC3D_Engine') {
    $link = Join-Path (Split-Path $PSScriptRoot -Parent) $name
    if (Test-Path -LiteralPath $link) {
        Write-Host "Already there: $link"
    } else {
        New-Item -ItemType Junction -Path $link -Target (Join-Path $PSScriptRoot $name) | Out-Null
        Write-Host "Linked: $link"
    }
}
