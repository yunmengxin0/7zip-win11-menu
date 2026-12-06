$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$repo = Split-Path $PSScriptRoot -Parent
$dist = Join-Path $PSScriptRoot 'dist'
$release = Join-Path $repo 'release'
$package = Join-Path $dist '7-Zip-Menu-x64.msix'
$certFile = Join-Path $dist '7-Zip-Menu.cer'
$signature = Get-AuthenticodeSignature -LiteralPath $package
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($certFile)
if ($signature.SignerCertificate.Thumbprint -ne $cert.Thumbprint -or
    $signature.Status -notin 'Valid','NotTrusted' -or $cert.Subject -ne 'CN=7-Zip Local Menu') {
    throw 'Expected an MSIX signed with the supplied project certificate.'
}
$msix = [IO.Compression.ZipFile]::OpenRead($package)
try {
    $stream = $msix.GetEntry('AppxManifest.xml').Open()
    try {
        $manifest = [xml]::new()
        $manifest.Load($stream)
    } finally { $stream.Dispose() }
} finally { $msix.Dispose() }
$version = [version]$manifest.Package.Identity.Version
$stem = "7-Zip-Menu-$version-win-x64"
[void][IO.Directory]::CreateDirectory($release)
$temp = [IO.Directory]::CreateDirectory((Join-Path $release ([guid]::NewGuid().ToString()))).FullName
try {
    $payload = [IO.Directory]::CreateDirectory((Join-Path $temp 'payload')).FullName
    foreach ($file in $package,$certFile,"$PSScriptRoot\Install.ps1","$PSScriptRoot\INSTALL.md",
        "$repo\DOC\License.txt","$repo\DOC\copying.txt","$repo\DOC\unRarLicense.txt") {
        Copy-Item -LiteralPath $file -Destination $payload
    }
    $zip = Join-Path $temp "$stem.zip"
    [IO.Compression.ZipFile]::CreateFromDirectory($payload,$zip)
    $checksum = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    Set-Content -LiteralPath "$zip.sha256" -Value "$checksum  $stem.zip" -Encoding ascii
    Move-Item -LiteralPath $zip,"$zip.sha256" -Destination $release -Force
    Get-Item -LiteralPath "$release\$stem.zip","$release\$stem.zip.sha256" | Select-Object FullName
} finally {
    if ((Split-Path $temp -Parent) -eq $release -and (Split-Path $temp -Leaf) -match '^[0-9a-f-]{36}$') {
        Remove-Item -LiteralPath $temp -Recurse -Force
    }
}
