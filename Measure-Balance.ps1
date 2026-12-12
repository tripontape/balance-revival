#Requires -Version 7.2
[CmdletBinding()]
param(
    [ValidateSet('Formats', 'Shared', 'Exclusive', 'Open')]
    [string] $Mode = 'Formats',

    [ValidateSet(44100, 48000, 96000)]
    [int] $SampleRate = 48000,

    [ValidateRange(1.0, 100.0)]
    [double] $BufferMs = 10,

    [ValidateRange(3, 86400)]
    [int] $Seconds = 10,

    [switch] $RenderFirst,
    [switch] $Polling,
    [switch] $Latency
)

$ErrorActionPreference = 'Stop'
if ($Latency -and $Seconds -lt 5) { throw 'Latency test requires at least five seconds.' }
$audioRegistry = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio'
$interfaceName = '{b3f8fa53-0004-438e-9003-51a46e139bfc},6'

function Find-BalanceEndpoint([string] $Direction, [int] $Flow) {
    $endpoints = @(foreach ($key in Get-ChildItem (Join-Path $audioRegistry $Direction)) {
        if ((Get-ItemPropertyValue $key.PSPath 'DeviceState') -ne 1) { continue }
        $properties = Get-ItemProperty (Join-Path $key.PSPath 'Properties')
        if ($properties.$interfaceName -eq 'Balance') {
            '{0.0.' + $Flow + '.00000000}.' + $key.PSChildName
        }
    })
    if ($endpoints.Count -ne 1) {
        throw "Expected one active Balance ${Direction} endpoint, found $($endpoints.Count)."
    }
    $endpoints[0]
}

$render = Find-BalanceEndpoint 'Render' 0
$capture = Find-BalanceEndpoint 'Capture' 1
if (-not ('BalanceRevival.Probe' -as [type])) {
    Add-Type -Path (Join-Path $PSScriptRoot 'WasapiProbe.cs')
}

switch ($Mode) {
    'Formats' {
        [BalanceRevival.Probe]::ListFormats($render)
        [BalanceRevival.Probe]::ListFormats($capture)
    }
    'Open' {
        [BalanceRevival.Probe]::CheckOpen($render, $false, $SampleRate, $BufferMs)
        [BalanceRevival.Probe]::CheckOpen($capture, $true, $SampleRate, $BufferMs)
    }
    'Shared' {
        if (-not [BalanceRevival.Probe]::Run(
            $render, $capture, 0, 0, 0, $BufferMs, $Seconds, $false, $false, $Latency
        )) {
            exit 1
        }
    }
    'Exclusive' {
        if (-not [BalanceRevival.Probe]::Run(
            $render, $capture, $SampleRate, 32, 24, $BufferMs, $Seconds, -not $Polling, -not $RenderFirst, $Latency
        )) {
            exit 1
        }
    }
}
