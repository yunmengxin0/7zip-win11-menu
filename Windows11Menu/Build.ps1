param(
    [string]$Runtime = "$env:ProgramFiles\7-Zip",
    [version]$Version
)
$ErrorActionPreference = 'Stop'
$menuSource = Join-Path $PSScriptRoot '..\CPP\7zip\UI\Explorer'
$out = Join-Path $PSScriptRoot 'dist'
$stage = Join-Path ([IO.Path]::GetTempPath()) ("SevenZip-menu-" + [guid]::NewGuid())
$subject = 'CN=7-Zip Local Menu'

if (!$PSBoundParameters.ContainsKey('Runtime') -and !(Test-Path -LiteralPath $Runtime)) {
    $installed = Get-AppxPackage -Name Local.SevenZip.ExplorerMenu | Select-Object -First 1
    if (!$installed) { throw 'Install 7-Zip 26.06 x64 or provide its files with -Runtime.' }
    $Runtime = $installed.InstallLocation
}

foreach ($name in '7z.dll','7z.exe','7zG.exe','7zFM.exe') {
    if ((Get-Item -LiteralPath (Join-Path $Runtime $name)).VersionInfo.FileVersion -ne '26.06') {
        throw "Expected the 7-Zip 26.06 x64 runtime in $Runtime"
    }
}
Push-Location $menuSource
try {
    # Upstream makefiles do not track all header dependencies.
    & nmake /nologo clean PLATFORM=x64
    if ($LASTEXITCODE) { throw 'Explorer extension clean failed' }
    & nmake /nologo PLATFORM=x64
    if ($LASTEXITCODE) { throw 'Explorer extension build failed' }
} finally { Pop-Location }

[void][IO.Directory]::CreateDirectory($stage)
[void][IO.Directory]::CreateDirectory($out)
try {
    foreach ($name in '7z.dll','7z.exe','7zG.exe','7zFM.exe','7z.sfx','7zCon.sfx','7-zip.chm','License.txt','Lang') {
        Copy-Item -LiteralPath (Join-Path $Runtime $name) -Destination $stage -Recurse
    }
    Copy-Item -LiteralPath (Join-Path $menuSource 'x64\7-zip.dll') -Destination $stage
    [xml]$manifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'AppxManifest.xml') -Raw
    if ($Version) { $manifest.Package.Identity.Version = $Version.ToString(4) }
    . (Join-Path $PSScriptRoot 'FileAssociations.ps1')
    Add-ArchiveFileTypes -Manifest $manifest -Runtime $stage
    $manifest.Save((Join-Path $stage 'AppxManifest.xml'))
    Add-Type -AssemblyName System.Drawing
    $icon = [Drawing.Icon]::ExtractAssociatedIcon((Join-Path $stage '7zFM.exe'))
    $bitmap = $icon.ToBitmap()
    try {
        foreach ($size in 44,150) {
            $logoName = if ($size -eq 44) { 'SmallLogo.png' } else { 'Logo.png' }
            $logo = [Drawing.Bitmap]::new($bitmap, $size, $size)
            try { $logo.Save((Join-Path $stage $logoName), [Drawing.Imaging.ImageFormat]::Png) }
            finally { $logo.Dispose() }
        }
    } finally { $bitmap.Dispose(); $icon.Dispose() }
    $package = Join-Path $out '7-Zip-Menu-x64.msix'
    & makeappx pack /d $stage /p $package /o
    if ($LASTEXITCODE) { throw 'MSIX packaging failed' }
    $cert = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Where-Object {
        $_.Subject -eq $subject -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date)
    } | Sort-Object NotAfter -Descending | Select-Object -First 1
    if (!$cert) {
        $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject $subject -KeyExportPolicy NonExportable -CertStoreLocation Cert:\CurrentUser\My -HashAlgorithm SHA256 -NotAfter (Get-Date).AddYears(2) -TextExtension '2.5.29.19={critical}{text}ca=0'
    }
    & signtool sign /fd SHA256 /s My /sha1 $cert.Thumbprint $package
    if ($LASTEXITCODE) { throw 'MSIX signing failed' }
    Export-Certificate -Cert $cert -FilePath (Join-Path $out '7-Zip-Menu.cer') -Force | Out-Null
    Write-Output "Signed $package ($($cert.Thumbprint))"
} finally {
    if ((Split-Path $stage -Parent) -eq [IO.Path]::GetTempPath().TrimEnd('\') -and (Split-Path $stage -Leaf) -match '^SevenZip-menu-[0-9a-f-]{36}$') {
        Remove-Item -LiteralPath $stage -Recurse -Force
    }
}
