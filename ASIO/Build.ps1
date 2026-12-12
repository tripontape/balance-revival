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
$resourceCompiler = Join-Path (Split-Path -Parent $Compiler) 'x86_64-w64-mingw32-windres.exe'
if (-not (Test-Path -LiteralPath $resourceCompiler -PathType Leaf)) {
    throw 'The LLVM-MinGW x64 resource compiler was not found next to the C++ compiler.'
}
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
    $resources = Join-Path $Output 'BufferPanel.obj'
    & $resourceCompiler -c 65001 -i BufferPanel.rc -O coff -o $resources
    if ($LASTEXITCODE) { throw "Resource build failed with exit code $LASTEXITCODE." }
    & $Compiler @flags -shared Driver.cpp Wasapi.cpp BufferSettings.cpp Exports.def $resources -lole32 -luuid -lavrt -ladvapi32 -luser32 -o (Join-Path $Output 'BalanceRevival.dll')
    if ($LASTEXITCODE) { throw "DLL build failed with exit code $LASTEXITCODE." }
    & $Compiler @flags -municode SmokeHost.cpp -lole32 -luuid -o (Join-Path $Output 'SmokeHost.exe')
    if ($LASTEXITCODE) { throw "Host build failed with exit code $LASTEXITCODE." }
} finally {
    Pop-Location
}
