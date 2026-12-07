param(
    [string]$Publisher = 'CN=7-Zip Local Menu'
)
$ErrorActionPreference = 'Stop'
$osBuild = [Environment]::OSVersion.Version.Build
if ([Environment]::OSVersion.Version.Major -lt 10 -or ([Environment]::OSVersion.Version.Major -eq 10 -and $osBuild -lt 22000)) {
    throw "This package requires Windows 11 (Build 22000 or later). Current OS build: $osBuild."
}
$payload = $PSScriptRoot
if (!(Test-Path -LiteralPath (Join-Path $payload '7-Zip-Menu-x64.msix'))) {
    $payload = Join-Path $PSScriptRoot 'dist'
}
$package = Join-Path $payload '7-Zip-Menu-x64.msix'
$certFile = Join-Path $payload '7-Zip-Menu.cer'
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($certFile)
$signature = Get-AuthenticodeSignature -LiteralPath $package
if ($signature.SignerCertificate.Thumbprint -ne $cert.Thumbprint -or $cert.Subject -ne $Publisher) {
    throw 'The package and the local signing certificate do not match.'
}

# Detect classic 7-Zip installations to warn about duplicate menu / Open With entries.
$classicFound = @()
foreach ($keyPath in @(
    'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
    'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*',
    'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*'
)) {
    Get-ItemProperty -Path $keyPath -ErrorAction SilentlyContinue | Where-Object {
        ($_.PSChildName -eq '7-Zip' -or ($_.DisplayName -like '7-Zip*' -and $_.DisplayName -notlike '7-Zip Windows 11 Menu*'))
    } | ForEach-Object {
        $classicFound += $_.DisplayName
    }
}
if ($classicFound.Count -eq 0) {
    foreach ($exe in "$env:ProgramFiles\7-Zip\7zFM.exe", "${env:ProgramFiles(x86)}\7-Zip\7zFM.exe") {
        if (Test-Path -LiteralPath $exe) { $classicFound += $exe }
    }
}
if ($classicFound.Count -gt 0) {
    Write-Warning ("Detected classic 7-Zip installation(s): " + ($classicFound -join '; ') +
        ". Installing side-by-side will show two 7-Zip entries in Open With and the classic menu. Use Setup.exe for guided classic uninstall.")
}

if (!(Test-Path "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)")) {
    $import = Start-Process -FilePath "$env:SystemRoot\System32\certutil.exe" -ArgumentList ('-addstore TrustedPeople "' + $certFile + '"') -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if ($import.ExitCode -ne 0) { throw 'Certificate import failed.' }
}
if ((Get-AuthenticodeSignature -LiteralPath $package).Status -ne 'Valid') {
    throw 'Windows could not verify the MSIX signature.'
}
Add-AppxPackage -Path $package -ForceTargetApplicationShutdown -ForceUpdateFromAnyVersion
Get-AppxPackage -Name Local.SevenZip.ExplorerMenu | Select-Object Name,Version,Status
