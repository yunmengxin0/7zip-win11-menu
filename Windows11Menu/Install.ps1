$ErrorActionPreference = 'Stop'
$payload = $PSScriptRoot
if (!(Test-Path -LiteralPath (Join-Path $payload '7-Zip-Menu-x64.msix'))) {
    $payload = Join-Path $PSScriptRoot 'dist'
}
$package = Join-Path $payload '7-Zip-Menu-x64.msix'
$certFile = Join-Path $payload '7-Zip-Menu.cer'
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($certFile)
$signature = Get-AuthenticodeSignature -LiteralPath $package
if ($signature.SignerCertificate.Thumbprint -ne $cert.Thumbprint -or $cert.Subject -ne 'CN=7-Zip Local Menu') {
    throw 'The package and the local signing certificate do not match.'
}
if (!(Test-Path "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)")) {
    $import = Start-Process -FilePath "$env:SystemRoot\System32\certutil.exe" -ArgumentList ('-addstore TrustedPeople "' + $certFile + '"') -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if ($import.ExitCode -ne 0) { throw 'Certificate import failed.' }
}
if ((Get-AuthenticodeSignature -LiteralPath $package).Status -ne 'Valid') {
    throw 'Windows could not verify the MSIX signature.'
}
Add-AppxPackage -Path $package
Get-AppxPackage -Name Local.SevenZip.ExplorerMenu | Select-Object Name,Version,Status
