[CmdletBinding(DefaultParameterSetName = 'Publish')]
param(
    [Parameter(ParameterSetName = 'Publish')][switch]$Replace,
    [Parameter(Mandatory, ParameterSetName = 'Recover')][switch]$RecoverOnly
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'PackageValidation.ps1')
. (Join-Path $PSScriptRoot 'SourceProvenance.ps1')
. (Join-Path $PSScriptRoot 'ReleasePublication.ps1')
$repo = Split-Path $PSScriptRoot -Parent
$dist = Join-Path $PSScriptRoot 'dist'
$release = Join-Path $repo 'release'
# 旧发布的恢复不依赖新的构建、版本号或源码状态。
Restore-ArtifactStore $release
if ($RecoverOnly) {
    if (Test-Path -LiteralPath $dist -PathType Container) { Invoke-WithArtifactStore $dist 'dist' {} }
    return
}
Assert-NativeMenu $repo
$temp = Join-Path ([IO.Path]::GetTempPath()) ('SevenZip-release-' + [guid]::NewGuid())
[void][IO.Directory]::CreateDirectory($temp)
try {
    # Snapshot first, then validate and publish exactly those bytes.
    $payload = Join-Path $temp 'payload'
    [void][IO.Directory]::CreateDirectory($payload)
    Invoke-WithArtifactStore $dist 'dist' {
        foreach ($name in (@(Get-BundleArtifactNames) + 'BuildInfo.json')) {
            Copy-Item -LiteralPath (Join-Path $dist $name) -Destination $payload
        }
    }
    $identity = Assert-ReleaseBundle $payload
    $upstreamVersion = Get-UpstreamVersion $repo
    $setup = Join-Path $payload '7-Zip-Menu-x64-Setup.exe'
    if ((Get-Item -LiteralPath $setup).VersionInfo.ProductVersion -cne $upstreamVersion) {
        throw "Setup product version differs from upstream $upstreamVersion. Rebuild before release."
    }
    $stem = "7-Zip-Menu-$upstreamVersion-win-x64"
    $output = Join-Path $temp 'output'
    [void][IO.Directory]::CreateDirectory($output)
    $sourceName = "7-Zip-Menu-$upstreamVersion-src.zip"
    Write-SourceArchive -Repo $repo -Bundle $payload -Destination (Join-Path $output $sourceName) -Version $identity.Version
    $setupName = "$stem-Setup.exe"
    $msiName = "$stem.msi"
    Copy-Item -LiteralPath $setup -Destination (Join-Path $output $setupName)
    Copy-Item -LiteralPath (Join-Path $payload '7-Zip-Menu-x64.msi') -Destination (Join-Path $output $msiName)
    foreach ($name in $setupName, $msiName, $sourceName) {
        $file = Join-Path $output $name
        $hash = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
        Set-Content -LiteralPath "$file.sha256" -Value "$hash  $name" -Encoding ascii
    }
    Publish-ArtifactSet -Output $output -Destination $release -Key $stem -Replace:$Replace |
        Select-Object FullName, Length
} finally {
    $resolvedTemp = [IO.Path]::GetFullPath($temp)
    if ((Split-Path $resolvedTemp -Parent) -eq [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') -and
        (Split-Path $resolvedTemp -Leaf) -match '^SevenZip-release-[0-9a-f-]{36}$') {
        try { Remove-Item -LiteralPath $resolvedTemp -Recurse -Force }
        catch { Write-Warning "Could not clean up release staging: $($_.Exception.Message)" }
    }
}
