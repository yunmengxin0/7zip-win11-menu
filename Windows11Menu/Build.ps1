param(
    [string]$Runtime = "$env:ProgramFiles\7-Zip",
    [version]$Version,
    [string]$Publisher = 'CN=7-Zip Local Menu',
    [string]$CertThumbprint,
    [string]$PfxPath,
    [SecureString]$PfxPassword,
    [string[]]$TimestampUrls = @('http://timestamp.digicert.com', 'http://timestamp.sectigo.com'),
    [switch]$NoTimestamp,
    [switch]$RequireTimestamp,
    [switch]$SkipSetup
)
$ErrorActionPreference = 'Stop'
$menuSource = Join-Path $PSScriptRoot '..\CPP\7zip\UI\Explorer'
$setupSource = Join-Path $PSScriptRoot 'Setup'
$out = Join-Path $PSScriptRoot 'dist'
$stage = Join-Path ([IO.Path]::GetTempPath()) ("SevenZip-menu-" + [guid]::NewGuid())

function Test-CertExportable {
    param([System.Security.Cryptography.X509Certificates.X509Certificate2]$Cert)
    try {
        $rsa = [System.Security.Cryptography.X509Certificates.RSACertificateExtensions]::GetRSAPrivateKey($Cert)
        if ($rsa -is [System.Security.Cryptography.RSACng]) {
            $exportFlags = [System.Security.Cryptography.CngExportPolicies]::AllowExport -bor [System.Security.Cryptography.CngExportPolicies]::AllowPlaintextExport
            return (($rsa.Key.ExportPolicy -band $exportFlags) -ne 0)
        }
        if ($rsa -is [System.Security.Cryptography.RSACryptoServiceProvider]) {
            return [bool]$rsa.CspKeyContainerInfo.Exportable
        }
    } catch {}
    return $false
}

function Get-PlainPassword {
    param([SecureString]$Secret)
    if (!$Secret) { return $null }
    $bstr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($Secret)
    try { return [Runtime.InteropServices.Marshal]::PtrToStringBSTR($bstr) }
    finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($bstr) }
}

function Invoke-CodeSign {
    param(
        [string]$FilePath,
        [string]$Thumbprint,
        [string]$PfxFile,
        [SecureString]$PfxSecret
    )
    $baseArgs = @('sign', '/fd', 'SHA256')
    if ($PfxFile) {
        $baseArgs += @('/f', $PfxFile)
        $plain = Get-PlainPassword $PfxSecret
        if ($null -ne $plain) { $baseArgs += @('/p', $plain) }
    } else {
        $baseArgs += @('/s', 'My', '/sha1', $Thumbprint)
    }

    if (!$NoTimestamp) {
        foreach ($url in $TimestampUrls) {
            & signtool @baseArgs /tr $url /td SHA256 $FilePath
            if ($LASTEXITCODE -eq 0) {
                Write-Output "Signed with RFC3161 timestamp ($url): $FilePath"
                return
            }
            Write-Warning "Timestamp server failed ($url), trying next..."
        }
        if ($RequireTimestamp) {
            throw "Failed to timestamp-sign $FilePath using configured TSA URLs."
        }
        Write-Warning "All timestamp servers failed; falling back to local signature without timestamp for $FilePath."
    }

    & signtool @baseArgs $FilePath
    if ($LASTEXITCODE -ne 0) { throw "Signing failed for $FilePath" }
}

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

function Get-UserCodeSigningCerts {
    $store = [System.Security.Cryptography.X509Certificates.X509Store]::new('My', 'CurrentUser')
    $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadOnly)
    try {
        $list = @()
        foreach ($c in $store.Certificates) {
            $isCodeSign = $false
            foreach ($eku in $c.Extensions) {
                if ($eku -is [System.Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension]) {
                    foreach ($oid in $eku.EnhancedKeyUsages) {
                        if ($oid.Value -eq '1.3.6.1.5.5.7.3.3') { $isCodeSign = $true; break }
                    }
                }
            }
            if ($isCodeSign) { $list += $c }
        }
        return $list
    } finally {
        $store.Close()
    }
}

# Resolve signing certificate
$cert = $null
if ($PfxPath) {
    if (!(Test-Path -LiteralPath $PfxPath)) { throw "PFX file not found: $PfxPath" }
    if (!$PfxPassword -and $env:SEVENZIP_SIGN_PFX_PASSWORD) {
        $PfxPassword = ConvertTo-SecureString -String $env:SEVENZIP_SIGN_PFX_PASSWORD -AsPlainText -Force
    }
    $cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new(
        $PfxPath,
        $PfxPassword,
        [System.Security.Cryptography.X509Certificates.X509KeyStorageFlags]::DefaultKeySet
    )
    if ($cert.Subject -ne $Publisher) {
        throw "PFX subject '$($cert.Subject)' does not match -Publisher '$Publisher'."
    }
} elseif ($CertThumbprint) {
    $cert = Get-UserCodeSigningCerts |
        Where-Object { $_.Thumbprint -eq $CertThumbprint -and $_.HasPrivateKey } |
        Select-Object -First 1
    if (!$cert) { throw "Signing certificate not found in CurrentUser\My: $CertThumbprint" }
    if ($cert.Subject -ne $Publisher) {
        throw "Certificate subject '$($cert.Subject)' does not match -Publisher '$Publisher'."
    }
} else {
    $candidates = @(Get-UserCodeSigningCerts | Where-Object {
        $_.Subject -eq $Publisher -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date)
    })
    if ($candidates.Count -gt 0) {
        # Prefer exportable release certs with longest validity over legacy non-exportable certs.
        $cert = $candidates |
            Sort-Object @{ Expression = { Test-CertExportable $_ }; Descending = $true },
                        @{ Expression = { $_.NotAfter }; Descending = $true } |
            Select-Object -First 1
    } else {
        $cert = New-SelfSignedCertificate `
            -Type CodeSigningCert `
            -Subject $Publisher `
            -KeyAlgorithm RSA `
            -KeyLength 3072 `
            -KeyExportPolicy Exportable `
            -CertStoreLocation Cert:\CurrentUser\My `
            -HashAlgorithm SHA256 `
            -NotAfter (Get-Date).AddYears(10) `
            -TextExtension '2.5.29.19={critical}{text}ca=0'
        Write-Warning "Created new 10-year exportable certificate ($($cert.Thumbprint)). Back it up with Windows11Menu\Manage-SigningCert.ps1 -ExportPfx!"
    }
}

[void][IO.Directory]::CreateDirectory($stage)
[void][IO.Directory]::CreateDirectory($out)
try {
    foreach ($name in '7z.dll','7z.exe','7zG.exe','7zFM.exe','7z.sfx','7zCon.sfx','7-zip.chm','License.txt','Lang') {
        Copy-Item -LiteralPath (Join-Path $Runtime $name) -Destination $stage -Recurse
    }
    Copy-Item -LiteralPath (Join-Path $menuSource 'x64\7-zip.dll') -Destination $stage

    [xml]$manifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'AppxManifest.xml') -Raw
    $manifest.Package.Identity.Publisher = $Publisher
    if ($Version) { $manifest.Package.Identity.Version = $Version.ToString(4) }
    $resolvedVersion = [version]$manifest.Package.Identity.Version
    $packageName = $manifest.Package.Identity.Name
    . (Join-Path $PSScriptRoot 'FileAssociations.ps1')
    Add-ArchiveFileTypes -Manifest $manifest -Runtime $stage
    $manifest.Save((Join-Path $stage 'AppxManifest.xml'))

    Add-Type -AssemblyName System.Drawing
    $setupStage = Join-Path ([IO.Path]::GetTempPath()) ("SevenZip-setup-" + [guid]::NewGuid())
    [void][IO.Directory]::CreateDirectory($setupStage)
    $icoPath = Join-Path $setupStage '7z.ico'
    $fmIcoSource = Join-Path $PSScriptRoot '..\CPP\7zip\UI\FileManager\FM.ico'
    if (Test-Path -LiteralPath $fmIcoSource) {
        Copy-Item -LiteralPath $fmIcoSource -Destination $icoPath -Force
        $icon = [Drawing.Icon]::new($fmIcoSource, 48, 48)
    } else {
        $icon = [Drawing.Icon]::ExtractAssociatedIcon((Join-Path $stage '7zFM.exe'))
        $icoStream = [IO.File]::Create($icoPath)
        try { $icon.Save($icoStream) } finally { $icoStream.Dispose() }
    }
    $bitmap = $icon.ToBitmap()
    try {
        foreach ($size in 44,150) {
            $logoName = if ($size -eq 44) { 'SmallLogo.png' } else { 'Logo.png' }
            $logo = [Drawing.Bitmap]::new($size, $size, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
            $graphics = [Drawing.Graphics]::FromImage($logo)
            try {
                $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                $graphics.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::HighQuality
                $graphics.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
                $graphics.Clear([Drawing.Color]::Transparent)
                $graphics.DrawImage($bitmap, 0, 0, $size, $size)
                $logo.Save((Join-Path $stage $logoName), [Drawing.Imaging.ImageFormat]::Png)
            } finally {
                $graphics.Dispose()
                $logo.Dispose()
            }
        }
    } finally {
        $bitmap.Dispose()
        $icon.Dispose()
    }

    $package = Join-Path $out '7-Zip-Menu-x64.msix'
    $certOut = Join-Path $out '7-Zip-Menu.cer'
    & makeappx pack /d $stage /p $package /o
    if ($LASTEXITCODE) { throw 'MSIX packaging failed' }

    Invoke-CodeSign -FilePath $package -Thumbprint $cert.Thumbprint -PfxFile $PfxPath -PfxSecret $PfxPassword
    Export-Certificate -Cert $cert -FilePath $certOut -Force | Out-Null
    Write-Output "Signed $package ($($cert.Thumbprint), valid until $($cert.NotAfter))"

    if (!$SkipSetup -and (Test-Path -LiteralPath (Join-Path $setupSource 'Setup.cpp'))) {
        Copy-Item -LiteralPath $package -Destination (Join-Path $setupStage '7-Zip-Menu-x64.msix')
        Copy-Item -LiteralPath $certOut -Destination (Join-Path $setupStage '7-Zip-Menu.cer')
        Copy-Item -LiteralPath (Join-Path $setupSource 'Setup.manifest') -Destination (Join-Path $setupStage 'Setup.manifest')
        Copy-Item -LiteralPath (Join-Path $setupSource 'Setup.rc') -Destination (Join-Path $setupStage 'Setup.rc')
        Copy-Item -LiteralPath (Join-Path $setupSource 'Setup.h') -Destination (Join-Path $setupStage 'Setup.h')

        $verStr = $resolvedVersion.ToString(4)
        $verHeader = @"
#pragma once
#define APP_VER_MAJOR $($resolvedVersion.Major)
#define APP_VER_MINOR $($resolvedVersion.Minor)
#define APP_VER_BUILD $($resolvedVersion.Build)
#define APP_VER_REV   $($resolvedVersion.Revision)
#define APP_VER_STR_A "$verStr"
#define APP_VER_STR   L"$verStr"
#define APP_PUBLISHER L"$Publisher"
#define APP_PACKAGE_NAME L"$packageName"
"@
        Set-Content -LiteralPath (Join-Path $setupStage 'SetupVersion.h') -Value $verHeader -Encoding utf8

        $resPath = Join-Path $setupStage 'Setup.res'
        $objPath = Join-Path $setupStage 'Setup.obj'
        $setupExe = Join-Path $out '7-Zip-Menu-x64-Setup.exe'

        & rc /nologo /I $setupStage /fo $resPath (Join-Path $setupStage 'Setup.rc')
        if ($LASTEXITCODE) { throw 'Setup resource compilation failed' }

        & cl /nologo /std:c++17 /O2 /MT /EHsc /W4 /utf-8 /DUNICODE /D_UNICODE `
            /I $setupStage /I $setupSource `
            /Fo:$objPath `
            /Fe:$setupExe `
            (Join-Path $setupSource 'Setup.cpp') `
            $resPath `
            /link /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup `
            user32.lib shell32.lib comctl32.lib advapi32.lib crypt32.lib wintrust.lib ole32.lib runtimeobject.lib shlwapi.lib version.lib
        if ($LASTEXITCODE) { throw 'Setup executable compilation failed' }

        Invoke-CodeSign -FilePath $setupExe -Thumbprint $cert.Thumbprint -PfxFile $PfxPath -PfxSecret $PfxPassword
        Write-Output "Built and signed $setupExe ($verStr)"
    }
} finally {
    foreach ($tmpDir in $stage, $setupStage) {
        if ($tmpDir -and (Test-Path -LiteralPath $tmpDir) -and
            (Split-Path $tmpDir -Parent) -eq [IO.Path]::GetTempPath().TrimEnd('\') -and
            (Split-Path $tmpDir -Leaf) -match '^SevenZip-(menu|setup)-[0-9a-f-]{36}$') {
            Remove-Item -LiteralPath $tmpDir -Recurse -Force
        }
    }
}
