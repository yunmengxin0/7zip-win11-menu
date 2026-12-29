param([string]$OldSetup, [switch]$IncludeInstalled, [string]$Dist)
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$repo = Split-Path $project -Parent
. (Join-Path $project 'ReleasePublication.ps1')
. (Join-Path $project 'SourceProvenance.ps1')
Assert-NativeMenu $repo
if (!$Dist) { $Dist = Join-Path $project 'dist' }
$Dist = (Get-Item -LiteralPath $Dist).FullName
$temp = Join-Path ([IO.Path]::GetTempPath()) ('SevenZip-tests-' + [guid]::NewGuid())
[void][IO.Directory]::CreateDirectory($temp)
try {
    $setupDir = Join-Path $project 'Setup'
    $fmDir = Join-Path $repo 'CPP\7zip\UI\FileManager'
    $manifest = [xml](Get-Content -LiteralPath (Join-Path $project 'AppxManifest.xml') -Raw)
    $version = $manifest.Package.Identity.Version
    Set-Content -LiteralPath (Join-Path $temp 'SetupVersion.h') -Encoding utf8 -Value "#define APP_VER_STR L`"$version`""
    Set-Content -LiteralPath (Join-Path $temp 'SetupContract.rc') -Encoding ascii -Value @(
        '#include <winres.h>', '#include "Setup.h"', '1 RT_MANIFEST "Setup.manifest"', 'IDI_APP_ICON ICON "FM.ico"')
    & rc /nologo /I $setupDir /I $fmDir /fo (Join-Path $temp 'SetupContract.res') (Join-Path $temp 'SetupContract.rc')
    if ($LASTEXITCODE) { throw 'Test resource compilation failed.' }
    $setupTest = Join-Path $temp 'SetupContract.exe'
    & cl /nologo /std:c++17 /EHsc /W4 /utf-8 /DUNICODE /D_UNICODE /I $temp `
        "/Fe:$setupTest" "/Fo:$temp\SetupContract.obj" (Join-Path $PSScriptRoot 'SetupContract.cpp') `
        (Join-Path $temp 'SetupContract.res') user32.lib shell32.lib comctl32.lib advapi32.lib crypt32.lib wintrust.lib ole32.lib runtimeobject.lib shlwapi.lib version.lib msi.lib /link /SUBSYSTEM:CONSOLE
    if ($LASTEXITCODE) { throw 'Installer contract compilation failed.' }
    & $setupTest
    if ($LASTEXITCODE) { throw 'Installer contract failed.' }
    $menuTest = Join-Path $temp 'MenuContract.exe'
    & cl /nologo /std:c++17 /EHsc /W4 /utf-8 /DUNICODE /D_UNICODE "/Fe:$menuTest" "/Fo:$temp\MenuContract.obj" `
        (Join-Path $PSScriptRoot 'MenuContract.cpp') ole32.lib shell32.lib user32.lib gdi32.lib uuid.lib advapi32.lib /link /SUBSYSTEM:CONSOLE
    if ($LASTEXITCODE) { throw 'Menu contract compilation failed.' }
    $fixtureDir = Join-Path $temp '中文 and spaces'
    [void][IO.Directory]::CreateDirectory($fixtureDir)
    $plain = Join-Path $fixtureDir '普通 文件.txt'
    Set-Content -LiteralPath $plain -Value 'menu contract fixture' -Encoding utf8
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = Join-Path $temp 'archive.zip'
    [IO.Compression.ZipFile]::CreateFromDirectory($fixtureDir, $zip)
    $dll = Join-Path $temp '7-zip.dll'
    Invoke-WithArtifactStore $Dist 'dist' {
        $build = Get-Content -LiteralPath (Join-Path $Dist 'BuildInfo.json') -Raw | ConvertFrom-Json
        Write-Output "Testing $($build.Version) from $Dist"
        if ($build.Version -ne $version) { Write-Warning "源码清单为 $version。可用 -Dist 指定其他构建目录。" }
        $package = [IO.Compression.ZipFile]::OpenRead((Join-Path $Dist '7-Zip-Menu-x64.msix'))
        try {
            foreach ($name in '7-zip.dll','7zG.exe','7z.dll','7z.exe') {
                $entry = $package.GetEntry($name)
                if (!$entry) { throw "MSIX 缺少 $name" }
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $temp $name))
            }
        } finally { $package.Dispose() }
    }
    foreach ($target in $plain, $fixtureDir, $zip) {
        & $menuTest --dll $dll $target
        if ($LASTEXITCODE) { throw "Menu contract failed for $target" }
        if ($IncludeInstalled) {
            & $menuTest $target
            if ($LASTEXITCODE) { throw "Registered menu contract failed for $target" }
        }
    }
    & (Join-Path $PSScriptRoot 'MenuActionsContract.ps1') -Runtime $temp -MenuTest $menuTest -Plain $plain -Zip $zip
    if (!$?) { throw '菜单操作回归测试失败。' }
    & (Join-Path $PSScriptRoot 'ExtractionContract.ps1') -Runtime $temp -MenuTest $menuTest
    if (!$?) { throw '解压回归测试失败。' }
    & (Join-Path $PSScriptRoot 'ReleaseContract.ps1') -OldSetup $OldSetup -Dist $Dist
    if (!$?) { throw 'Release contract failed.' }
} finally {
    $resolved = [IO.Path]::GetFullPath($temp)
    if ((Split-Path $resolved -Parent) -eq [IO.Path]::GetTempPath().TrimEnd('\') -and
        (Split-Path $resolved -Leaf) -match '^SevenZip-tests-[0-9a-f-]{36}$') {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
