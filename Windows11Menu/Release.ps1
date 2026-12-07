$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$repo = Split-Path $PSScriptRoot -Parent
$dist = Join-Path $PSScriptRoot 'dist'
$release = Join-Path $repo 'release'
$package = Join-Path $dist '7-Zip-Menu-x64.msix'
$setupExe = Join-Path $dist '7-Zip-Menu-x64-Setup.exe'
$certFile = Join-Path $dist '7-Zip-Menu.cer'

$signature = Get-AuthenticodeSignature -LiteralPath $package
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($certFile)
if ($signature.SignerCertificate.Thumbprint -ne $cert.Thumbprint -or
    $signature.Status -in 'HashMismatch','NotSigned','Incompatible' -or $cert.Subject -ne 'CN=7-Zip Local Menu') {
    throw "Expected an MSIX signed with the supplied project certificate (got status=$($signature.Status))."
}
if (!(Test-Path -LiteralPath $setupExe)) {
    throw "Expected single-file installer at $setupExe. Run Build.ps1 without -SkipSetup."
}
$setupSig = Get-AuthenticodeSignature -LiteralPath $setupExe
if ($setupSig.SignerCertificate.Thumbprint -ne $cert.Thumbprint -or
    $setupSig.Status -in 'HashMismatch','NotSigned','Incompatible') {
    throw "Expected Setup.exe signed with the same project certificate as the MSIX (got status=$($setupSig.Status))."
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

# 1. Publish standalone single-file Setup.exe + .sha256
$releaseSetup = Join-Path $release "$stem-Setup.exe"
Copy-Item -LiteralPath $setupExe -Destination $releaseSetup -Force
$setupChecksum = (Get-FileHash -LiteralPath $releaseSetup -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -LiteralPath "$releaseSetup.sha256" -Value "$setupChecksum  $stem-Setup.exe" -Encoding ascii

# 2. Publish full ZIP archive (contains Setup.exe + raw MSIX + CER + Install.ps1 + docs + licenses)
$temp = [IO.Directory]::CreateDirectory((Join-Path $release ([guid]::NewGuid().ToString()))).FullName
try {
    $payload = [IO.Directory]::CreateDirectory((Join-Path $temp 'payload')).FullName
    Copy-Item -LiteralPath $setupExe -Destination (Join-Path $payload "$stem-Setup.exe")
    foreach ($file in $package,$certFile,"$PSScriptRoot\Install.ps1","$PSScriptRoot\INSTALL.md",
        "$repo\DOC\License.txt","$repo\DOC\copying.txt","$repo\DOC\unRarLicense.txt") {
        Copy-Item -LiteralPath $file -Destination $payload
    }
    $zip = Join-Path $temp "$stem.zip"
    [IO.Compression.ZipFile]::CreateFromDirectory($payload,$zip)
    $checksum = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    Set-Content -LiteralPath "$zip.sha256" -Value "$checksum  $stem.zip" -Encoding ascii
    Move-Item -LiteralPath $zip,"$zip.sha256" -Destination $release -Force
    Get-Item -LiteralPath $releaseSetup,"$releaseSetup.sha256","$release\$stem.zip","$release\$stem.zip.sha256" | Select-Object FullName, Length
} finally {
    if ((Split-Path $temp -Parent) -eq $release -and (Split-Path $temp -Leaf) -match '^[0-9a-f-]{36}$') {
        Remove-Item -LiteralPath $temp -Recurse -Force
    }
}
