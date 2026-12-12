#Requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Sdk = (Join-Path $PSScriptRoot 'vendor\asio-sdk'),
    [Parameter(Mandatory)]
    [string] $Compiler,
    [string] $Output = (Join-Path $PSScriptRoot 'build')
)

$ErrorActionPreference = 'Stop'
$Sdk = (Resolve-Path -LiteralPath $Sdk).ProviderPath
$Compiler = (Get-Command $Compiler -CommandType Application -ErrorAction Stop).Source
foreach ($file in 'asio.h', 'asiosys.h', 'iasiodrv.h') {
    if (-not (Test-Path -LiteralPath (Join-Path $Sdk "common\$file") -PathType Leaf)) {
        throw "ASIO SDK header common/$file is missing."
    }
}
$Output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
New-Item -ItemType Directory -Path $Output -Force | Out-Null
$flags = @('-std=c++20', '-Wall', '-Wextra', '-Wpedantic', '-Werror', '-O2', '-static', '-I', (Join-Path $Sdk 'common'))
Push-Location -LiteralPath $PSScriptRoot
try {
    & $Compiler @flags -shared Driver.cpp Wasapi.cpp Exports.def -lole32 -luuid -lavrt -o (Join-Path $Output 'BalanceRevival.dll')
    if ($LASTEXITCODE) { throw "DLL build failed with exit code $LASTEXITCODE." }
    & $Compiler @flags -municode SmokeHost.cpp -lole32 -luuid -o (Join-Path $Output 'SmokeHost.exe')
    if ($LASTEXITCODE) { throw "Host build failed with exit code $LASTEXITCODE." }
} finally {
    Pop-Location
}
