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
    [string]$WixPath = 'wix',
    [switch]$SkipSetup
)
$ErrorActionPreference = 'Stop'
$dist = Join-Path $PSScriptRoot 'dist'
$work = Join-Path ([IO.Path]::GetTempPath()) ('SevenZip-build-' + [guid]::NewGuid())
$source = Join-Path $work 'source'
$stage = Join-Path $work 'package'
$setupStage = Join-Path $work 'setup'
$out = Join-Path $work 'out'
. (Join-Path $PSScriptRoot 'PackageValidation.ps1')
. (Join-Path $PSScriptRoot 'SourceProvenance.ps1')
. (Join-Path $PSScriptRoot 'ReleasePublication.ps1')
if ($NoTimestamp -and $RequireTimestamp) { throw '-NoTimestamp and -RequireTimestamp cannot be combined.' }
Invoke-WithArtifactStore $dist 'dist' {}
$tools = 'nmake','cl','link','rc','makepri','makeappx','signtool'
foreach ($tool in $tools) {
    if (!(Get-Command $tool -CommandType Application -ErrorAction SilentlyContinue)) {
        throw "Missing build tool: $tool. Open an x64 Visual Studio developer shell with the Windows SDK."
    }
}
if (!$SkipSetup) {
    $wix = (Get-Command $WixPath -CommandType Application -ErrorAction Stop).Source
}
$repo = Split-Path $PSScriptRoot -Parent
Assert-NativeMenu $repo
$buildInputs = @(Get-BuildInputs $repo)
$sourceIdentity = Get-BuildSourceIdentity -Repo $repo -Inputs $buildInputs
$upstreamVersion = Get-UpstreamVersion $repo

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
    if (!$installed) { throw "Install 7-Zip $upstreamVersion x64 or provide its files with -Runtime." }
    $Runtime = $installed.InstallLocation
}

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

try {
    [void][IO.Directory]::CreateDirectory($stage)
    [void][IO.Directory]::CreateDirectory($setupStage)
    [void][IO.Directory]::CreateDirectory($out)
    Copy-BuildInputSnapshot -Repo $repo -Destination $source -Inputs $buildInputs
    Assert-NativeMenu $source
    $guiSource = Join-Path $source 'CPP\7zip\UI\GUI'
    Push-Location $guiSource
    try {
        & nmake /nologo PLATFORM=x64
        if ($LASTEXITCODE) { throw '7zG.exe 编译失败' }
    } finally { Pop-Location }
    Copy-Item -LiteralPath (Join-Path $guiSource 'x64\7zG.exe') -Destination $stage
    foreach ($name in (@(Get-RuntimeRootFiles) + 'Lang')) {
        if ($name -eq '7zG.exe') { continue }
        Copy-Item -LiteralPath (Join-Path $Runtime $name) -Destination $stage -Recurse
    }
    foreach ($name in '7z.dll','7z.exe','7zG.exe','7zFM.exe') {
        $binary = Get-Item -LiteralPath (Join-Path $stage $name)
        if ($binary.VersionInfo.FileVersion -ne $upstreamVersion -or (Get-PortableExecutableMachine $binary.FullName) -ne 0x8664) {
            throw "Expected the 7-Zip $upstreamVersion x64 runtime: $name in $Runtime"
        }
    }
    $runtimeFiles = @(Get-ChildItem -LiteralPath $stage -File -Recurse | ForEach-Object {
        [pscustomobject]@{ Path = $_.FullName.Substring($stage.Length + 1).Replace('\', '/');
            Sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
    })

    $menuSource = Join-Path $source 'CPP\7zip\UI\Explorer'
    $setupSource = Join-Path $source 'Windows11Menu\Setup'
    Push-Location $menuSource
    try {
        & nmake /nologo PLATFORM=x64
        if ($LASTEXITCODE) { throw 'Explorer extension build failed' }
    } finally { Pop-Location }
    Copy-Item -LiteralPath (Join-Path $menuSource 'x64\7-zip.dll') -Destination $stage

    [xml]$manifest = Get-Content -LiteralPath (Join-Path $source 'Windows11Menu\AppxManifest.xml') -Raw
    $manifest.Package.Identity.Publisher = $Publisher
    if ($Version) { $manifest.Package.Identity.Version = $Version.ToString(4) }
    $resolvedVersion = [version]$manifest.Package.Identity.Version
    $upstream = [version]$upstreamVersion
    if ($resolvedVersion.Major -ne $upstream.Major -or $resolvedVersion.Minor -ne $upstream.Minor) {
        throw "Package version $resolvedVersion must match the upstream major and minor version $upstreamVersion."
    }
    $packageName = $manifest.Package.Identity.Name
    . (Join-Path $source 'Windows11Menu\FileAssociations.ps1')
    Add-ArchiveFileTypes -Manifest $manifest -Runtime $stage
    $manifest.Save((Join-Path $stage 'AppxManifest.xml'))

    Add-Type -AssemblyName System.Drawing
    $icoPath = Join-Path $setupStage '7z.ico'
    $fmIcoSource = Join-Path $source 'CPP\7zip\UI\FileManager\FM.ico'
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
        # 任务栏按目标尺寸查找图标，浅色和深色主题都提供无底板版本。
        foreach ($size in 44,150,16,20,24,30,32,36,40,48,60,64,72,80,96,256) {
            $logoNames = switch ($size) {
                44 { 'SmallLogo.png' }
                150 { 'Logo.png' }
                default {
                    "SmallLogo.targetsize-$size.png"
                    "SmallLogo.targetsize-${size}_altform-unplated.png"
                    "SmallLogo.targetsize-${size}_altform-lightunplated.png"
                }
            }
            $logo = [Drawing.Bitmap]::new($size, $size, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
            $graphics = [Drawing.Graphics]::FromImage($logo)
            try {
                $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                $graphics.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::HighQuality
                $graphics.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
                $graphics.Clear([Drawing.Color]::Transparent)
                $graphics.DrawImage($bitmap, 0, 0, $size, $size)
                foreach ($logoName in $logoNames) {
                    $logo.Save((Join-Path $stage $logoName), [Drawing.Imaging.ImageFormat]::Png)
                }
            } finally {
                $graphics.Dispose()
                $logo.Dispose()
            }
        }
    } finally {
        $bitmap.Dispose()
        $icon.Dispose()
    }

    $priConfig = Join-Path $setupStage 'priconfig.xml'
    & makepri createconfig /cf $priConfig /dq en-US /pv 10.0.0
    if ($LASTEXITCODE) { throw 'MSIX resource configuration failed' }
    $pri = Join-Path $setupStage 'resources.pri'
    & makepri new /pr $stage /cf $priConfig /of $pri
    if ($LASTEXITCODE) { throw 'MSIX resource indexing failed' }
    Copy-Item -LiteralPath $pri -Destination $stage

    $package = Join-Path $out '7-Zip-Menu-x64.msix'
    $certOut = Join-Path $out '7-Zip-Menu.cer'
    & makeappx pack /d $stage /p $package /o
    if ($LASTEXITCODE) { throw 'MSIX packaging failed' }

    Invoke-CodeSign -FilePath $package -Thumbprint $cert.Thumbprint -PfxFile $PfxPath -PfxSecret $PfxPassword
    Export-Certificate -Cert $cert -FilePath $certOut -Force | Out-Null
    Write-Output "Signed $package ($($cert.Thumbprint), valid until $($cert.NotAfter))"

    if (!$SkipSetup) {
        Copy-Item -LiteralPath $package -Destination (Join-Path $setupStage '7-Zip-Menu-x64.msix')
        Copy-Item -LiteralPath $certOut -Destination (Join-Path $setupStage '7-Zip-Menu.cer')
        Copy-Item -LiteralPath (Join-Path $setupSource 'Setup.manifest') -Destination (Join-Path $setupStage 'Setup.manifest')
        Copy-Item -LiteralPath (Join-Path $setupSource 'Setup.rc') -Destination (Join-Path $setupStage 'Setup.rc')
        Copy-Item -LiteralPath (Join-Path $setupSource 'Setup.h') -Destination (Join-Path $setupStage 'Setup.h')

        $verStr = $resolvedVersion.ToString(4)
        $cppPublisher = $Publisher.Replace('\', '\\').Replace('"', '\"')
        $cppPackageName = $packageName.Replace('\', '\\').Replace('"', '\"')
        $verHeader = @"
#pragma once
#define APP_VER_MAJOR $($resolvedVersion.Major)
#define APP_VER_MINOR $($resolvedVersion.Minor)
#define APP_VER_BUILD $($resolvedVersion.Build)
#define APP_VER_REV   $($resolvedVersion.Revision)
#define APP_VER_STR_A "$verStr"
#define APP_VER_STR   L"$verStr"
#define APP_UPSTREAM_VERSION_A "$upstreamVersion"
#define APP_UPSTREAM_VERSION L"$upstreamVersion"
#define APP_PUBLISHER L"$cppPublisher"
#define APP_PACKAGE_NAME L"$cppPackageName"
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
            user32.lib shell32.lib comctl32.lib advapi32.lib crypt32.lib wintrust.lib ole32.lib runtimeobject.lib shlwapi.lib version.lib msi.lib
        if ($LASTEXITCODE) { throw 'Setup executable compilation failed' }

        Invoke-CodeSign -FilePath $setupExe -Thumbprint $cert.Thumbprint -PfxFile $PfxPath -PfxSecret $PfxPassword
        Write-Output "Built and signed $setupExe ($verStr)"

        $msi = Join-Path $out '7-Zip-Menu-x64.msi'
        # MSI uses three fields. Encode both internal revision fields in the last one.
        if ($resolvedVersion.Build -gt 255 -or $resolvedVersion.Revision -gt 255) {
            throw 'The build and revision fields must each fit in one byte for MSI packaging.'
        }
        $msiRevision = $resolvedVersion.Build * 256 + $resolvedVersion.Revision
        $msiVersion = "$($resolvedVersion.Major).$($resolvedVersion.Minor).$msiRevision"
        $msiSource = Join-Path $source 'Windows11Menu/Setup/MenuInstaller.wxs'
        & $wix build -arch x64 -pdbtype none -d "SetupExe=$setupExe" -d "UpstreamVersion=$upstreamVersion" `
            -d "InstallerVersion=$msiVersion" -out $msi $msiSource
        if ($LASTEXITCODE) { throw 'MSI packaging failed' }
        Invoke-CodeSign -FilePath $msi -Thumbprint $cert.Thumbprint -PfxFile $PfxPath -PfxSecret $PfxPassword
        $null = Assert-ReleaseBundle -Directory $out -RequireTimestamp ([bool]$RequireTimestamp)
        Write-Output "Built and signed $msi ($upstreamVersion)"
    }

    # 发布时会核对源码 ZIP 和包内运行库是否仍与本次构建一致。
    $outputs = @(Get-ChildItem -LiteralPath $out -File | ForEach-Object {
        [pscustomobject]@{ Name = $_.Name; Sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
    })
    $sourceIdentity['Version'] = $resolvedVersion.ToString(4)
    $sourceIdentity['Inputs'] = $buildInputs
    $sourceIdentity['Runtime'] = $runtimeFiles
    $sourceIdentity['Outputs'] = $outputs
    $sourceIdentity | ConvertTo-Json -Depth 5 |
        Set-Content -LiteralPath (Join-Path $out 'BuildInfo.json') -Encoding utf8
    $staleFiles = @(if ($SkipSetup) { '7-Zip-Menu-x64-Setup.exe'; '7-Zip-Menu-x64.msi' })
    $null = Publish-ArtifactSet -Output $out -Destination $dist -Key 'dist' -Replace -Remove $staleFiles
} finally {
    $resolved = [IO.Path]::GetFullPath($work)
    if ((Test-Path -LiteralPath $resolved) -and
        (Split-Path $resolved -Parent) -eq [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') -and
        (Split-Path $resolved -Leaf) -match '^SevenZip-build-[0-9a-f-]{36}$') {
        try { Remove-Item -LiteralPath $resolved -Recurse -Force }
        catch { Write-Warning "Could not clean up build staging: $($_.Exception.Message)" }
    }
}
