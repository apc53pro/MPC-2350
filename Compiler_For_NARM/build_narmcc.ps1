$ErrorActionPreference = 'Stop'
$compiler = Get-Command g++ -ErrorAction Stop
& $compiler.Source -std=c++17 -O2 -DNDEBUG narmcc.cpp -o narmcc.exe
if ($LASTEXITCODE -ne 0) { throw "NARMCC build failed with exit code $LASTEXITCODE" }
Write-Host "Built $((Resolve-Path .\narmcc.exe).Path)"
