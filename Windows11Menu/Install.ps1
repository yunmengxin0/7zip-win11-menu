param(
    [string]$Publisher,
    [switch]$AllowDowngrade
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
. (Join-Path $PSScriptRoot 'PackageValidation.ps1')
$identity = Get-PackageIdentity $package
if (!$Publisher) { $Publisher = $identity.Publisher }
if ($identity.Name -ne 'Local.SevenZip.ExplorerMenu' -or $identity.Publisher -ne $Publisher) {
    throw 'Unexpected MSIX identity.'
}
$certFile = Join-Path $payload '7-Zip-Menu.cer'
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($certFile)
$signature = Get-AuthenticodeSignature -LiteralPath $package
Assert-BundleSignature -Path $package -Thumbprint $cert.Thumbprint -RequireTimestamp $false
if ($signature.SignerCertificate.Thumbprint -ne $cert.Thumbprint -or $cert.Subject -ne $Publisher) {
    throw 'The package and the local signing certificate do not match.'
}
$installer = New-Object -ComObject WindowsInstaller.Installer
foreach ($product in $installer.RelatedProducts('{8E845666-D44C-4A3C-9F37-E4C8308D2B12}')) {
    if ($installer.ProductState($product) -eq 5) {
        throw 'MSI manages this installation. Use the MSI to repair, upgrade or uninstall.'
    }
}
$installed = @(Get-AppxPackage -Name $identity.Name -ErrorAction Stop | Where-Object Publisher -eq $Publisher)
foreach ($existing in $installed) {
    if ([version]$existing.Version -gt $identity.Version -and !$AllowDowngrade) {
        throw "Installed version $($existing.Version) is newer than $($identity.Version). Explicitly pass -AllowDowngrade to proceed."
    }
}

# Detect classic 7-Zip installations to warn about duplicate menu / Open With entries.
$classicFound = @()
foreach ($keyPath in @(
    'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
    'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*',
    'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*'
)) {
    Get-ItemProperty -Path $keyPath -ErrorAction SilentlyContinue | Where-Object {
        Test-ClassicProduct $_
    } | ForEach-Object {
        $classicFound += $_.DisplayName
    }
}
if ($classicFound.Count -gt 0) {
    Write-Warning ("Detected classic 7-Zip installation(s): " + ($classicFound -join '; ') +
        ". Installing side-by-side will show two 7-Zip entries in Open With and the classic menu. Use Setup.exe for guided classic uninstall.")
}

if ($signature.Status -ne 'Valid' -and !(Test-Path "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)")) {
    $import = Start-Process -FilePath "$env:SystemRoot\System32\certutil.exe" -ArgumentList ('-addstore TrustedPeople "' + $certFile + '"') -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if ($import.ExitCode -ne 0) { throw 'Certificate import failed.' }
}
if ((Get-AuthenticodeSignature -LiteralPath $package).Status -ne 'Valid') {
    throw 'Windows could not verify the MSIX signature.'
}
Add-AppxPackage -Path $package -ForceUpdateFromAnyVersion:$AllowDowngrade -ErrorAction Stop
$actual = @(Get-AppxPackage -Name $identity.Name -ErrorAction Stop | Where-Object Publisher -eq $Publisher)
if ($actual.Count -ne 1 -or [version]$actual[0].Version -ne $identity.Version -or $actual[0].Status -ne 'Ok') {
    throw 'Deployment did not produce a single healthy package at the requested version.'
}
$actual | Select-Object Name,Version,Status
