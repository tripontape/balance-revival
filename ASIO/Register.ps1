#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess)]
param(
    [string] $Dll = (Join-Path $PSScriptRoot 'build\BalanceRevival.dll'),
    [switch] $Machine,
    [switch] $Unregister
)

$ErrorActionPreference = 'Stop'
$classId = '{D4EEA091-6B46-4408-93A0-FC038515FA27}'
$driverName = 'Balance Revival'
$asioPath = "SOFTWARE\ASIO\$driverName"
$comPath = "SOFTWARE\Classes\CLSID\$classId"
$serverPath = "$comPath\InprocServer32"
$hive = if ($Machine) { 'LocalMachine' } else { 'CurrentUser' }
$registry = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hive, 'Registry64')
try {
    $item = $registry.OpenSubKey($asioPath)
    if ($item) {
        try {
            if ($item.GetValue('CLSID') -ne $classId) {
                throw "Existing ASIO registration at $hive\$asioPath belongs to another class."
            }
        } finally { $item.Dispose() }
    }

    $server = $registry.OpenSubKey($serverPath)
    $installedDll = if ($server) {
        try { $server.GetValue('') } finally { $server.Dispose() }
    }
    $class = $registry.OpenSubKey($comPath)
    if ($class) {
        try {
            if ($class.GetValue('') -ne $driverName) {
                throw "Existing COM registration at $hive\$comPath belongs to another driver."
            }
        } finally { $class.Dispose() }
    }

    if ($Unregister) {
        if ($PSCmdlet.ShouldProcess("$hive registration for $driverName", 'Unregister')) {
            $registry.DeleteSubKeyTree($asioPath, $false)
            $registry.DeleteSubKeyTree($comPath, $false)
        }
        return
    }

    $Dll = (Resolve-Path -LiteralPath $Dll).ProviderPath
    if ($installedDll -and $installedDll -ne $Dll) {
        throw "Unregister the current $driverName DLL at '$installedDll' before changing its location."
    }
    if (-not $PSCmdlet.ShouldProcess("$hive registration for $driverName", 'Register')) { return }
    try {
        $key = $registry.CreateSubKey($comPath)
        try { $key.SetValue('', $driverName) } finally { $key.Dispose() }
        $key = $registry.CreateSubKey($serverPath)
        try {
            $key.SetValue('', $Dll)
            $key.SetValue('ThreadingModel', 'Both')
        } finally { $key.Dispose() }
        $key = $registry.CreateSubKey($asioPath)
        try {
            $key.SetValue('CLSID', $classId)
            $key.SetValue('Description', $driverName)
        } finally { $key.Dispose() }
    } catch {
        if (-not $item) {
            try { $registry.DeleteSubKeyTree($asioPath, $false) } catch { Write-Verbose $_ }
        }
        if (-not $class) {
            try { $registry.DeleteSubKeyTree($comPath, $false) } catch { Write-Verbose $_ }
        }
        throw
    }
} finally {
    $registry.Dispose()
}
