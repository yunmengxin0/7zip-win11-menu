param([string]$OldSetup, [string]$Dist)
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
. (Join-Path $project 'PackageValidation.ps1')
. (Join-Path $project 'SourceProvenance.ps1')
. (Join-Path $project 'ReleasePublication.ps1')
if (!$Dist) { $Dist = Join-Path $project 'dist' }
$Dist = (Get-Item -LiteralPath $Dist).FullName
$temp = Join-Path ([IO.Path]::GetTempPath()) ('SevenZip-release-test-' + [guid]::NewGuid())
[void][IO.Directory]::CreateDirectory($temp)
$testCert = $null
function Expect-Rejection([scriptblock]$Action, [string]$Pattern) {
    try { & $Action | Out-Null }
    catch {
        if ($_.Exception.Message -notmatch $Pattern) { throw }
        Write-Output "PASS: rejected $Pattern"
        return
    }
    throw "Validation incorrectly accepted $Pattern"
}
try {
    $pin = Join-Path $temp 'pin'
    [void][IO.Directory]::CreateDirectory((Join-Path $pin 'CPP\7zip\UI\Explorer'))
    [IO.File]::WriteAllText((Join-Path $pin 'CPP\7zip\UI\Explorer\ContextMenu.cpp'), 'changed')
    [IO.File]::WriteAllText((Join-Path $pin 'CPP\7zip\UI\Explorer\ContextMenu.h'), 'changed')
    Expect-Rejection { Assert-NativeMenu $pin } 'Native menu differs'
    $fixtureEntry = @{ Publisher = 'Igor Pavlov'; PSChildName = '7-Zip'; InstallLocation = $temp; DisplayName = '7-Zip 26.06 (x64)' }
    if (Test-ClassicProduct $fixtureEntry) { throw 'Missing classic application was detected.' }
    [IO.File]::WriteAllText((Join-Path $temp '7zFM.exe'), 'fixture')
    if (!(Test-ClassicProduct $fixtureEntry)) { throw 'Original EXE was not detected.' }
    foreach ($name in '7-Zip Theme Manager','7-Zip 26.06 Windows 11 Menu (MSI)') {
        $fixtureEntry.DisplayName = $name
        if (Test-ClassicProduct $fixtureEntry) { throw "Misidentified $name" }
    }
    $fixtureEntry.PSChildName = '{23170F69-40C1-2702-2606-000001000000}'
    $fixtureEntry.DisplayName = '7-Zip 26.06 (x64 edition)'
    if (!(Test-ClassicProduct $fixtureEntry)) { throw 'Original MSI was not detected.' }
    $wix = [xml](Get-Content -LiteralPath (Join-Path $project 'Setup\MenuInstaller.wxs') -Raw)
    $actions = $wix.Wix.Package.InstallExecuteSequence.Custom
    if (($actions | Where-Object Action -eq 'InstallMenuAppx').Condition -notmatch 'OR REINSTALL' -or
        ($actions | Where-Object Action -eq 'UninstallMenuAppx').Condition -notmatch 'NOT UPGRADINGPRODUCTCODE' -or
        @($wix.Wix.Package.CustomAction | Where-Object ExeCommand -like '*--msi-driver*').Count -ne 2) {
        throw 'Missing MSI repair, upgrade or driver guard.'
    }
    # Read actual MSI tables without running any custom actions.
    $installer = New-Object -ComObject WindowsInstaller.Installer
    $database = $installer.OpenDatabase((Join-Path $dist '7-Zip-Menu-x64.msi'), 0)
    foreach ($table in 'InstallExecuteSequence','CustomAction') {
        $field = if ($table -eq 'CustomAction') { 'Target' } else { 'Condition' }
        $view = $database.OpenView("SELECT Action, $field FROM $table")
        $view.Execute()
        $values = @{}
        while ($row = $view.Fetch()) { $values[$row.StringData(1)] = $row.StringData(2) }
        $view.Close()
        foreach ($action in $wix.Wix.Package.CustomAction) {
            $expected = if ($field -eq 'Target') { $action.ExeCommand } else {
                ($actions | Where-Object Action -eq $action.Id).Condition
            }
            if ($values[$action.Id] -cne $expected) { throw "Unexpected MSI $field for $($action.Id)" }
        }
    }
    $view = $database.OpenView("SELECT Action, Sequence FROM InstallExecuteSequence")
    $view.Execute()
    $sequence = @{}
    while ($row = $view.Fetch()) { $sequence[$row.StringData(1)] = $row.IntegerData(2) }
    $view.Close()
    $last = 0
    foreach ($step in 'InstallFiles','InstallMenuAppx','RegisterProduct','InstallExecute','RemoveExistingProducts','InstallFinalize') {
        if ($sequence[$step] -le $last) { throw "Unsafe upgrade sequence at $step" }
        $last = $sequence[$step]
    }
    Write-Output 'PASS: deployment precedes product registration and removal of prior MSI'
    $view = $database.OpenView("SELECT Property, Value FROM Property")
    $view.Execute()
    $properties = @{}
    while ($row = $view.Fetch()) { $properties[$row.StringData(1)] = $row.StringData(2) }
    $view.Close()
    $fixtureEntry.PSChildName = $properties.ProductCode
    $fixtureEntry.DisplayName = $properties.ProductName
    $fixtureEntry.Publisher = $properties.Manufacturer
    if ((Test-ClassicProduct $fixtureEntry) -or $properties.UpgradeCode -ne '{8E845666-D44C-4A3C-9F37-E4C8308D2B12}') {
        throw 'Incorrect MSI identity.'
    }
    $msixVersion = [version](Get-PackageIdentity (Join-Path $dist '7-Zip-Menu-x64.msix')).Version
    if ($properties.ProductVersion -ne "$($msixVersion.Major).$($msixVersion.Minor).$($msixVersion.Build * 256 + $msixVersion.Revision)") {
        throw 'MSI and MSIX versions differ.'
    }
    Write-Output 'PASS: classic detection and MSI repair/upgrade conditions'
    $null = Assert-ReleaseBundle $dist
    Write-Output 'PASS: current signed/timestamped bundle, embedded MSIX/CER and version agree'
    $archive = [IO.Compression.ZipFile]::OpenRead((Join-Path $dist '7-Zip-Menu-x64.msix'))
    try {
        $reader = [IO.StreamReader]::new($archive.GetEntry('AppxManifest.xml').Open())
        try { [xml]$manifest = $reader.ReadToEnd() } finally { $reader.Dispose() }
        $ns = [Xml.XmlNamespaceManager]::new($manifest.NameTable)
        $ns.AddNamespace('appx', 'http://schemas.microsoft.com/appx/manifest/foundation/windows10')
        $ns.AddNamespace('com', 'http://schemas.microsoft.com/appx/manifest/com/windows10')
        $ns.AddNamespace('desktop4', 'http://schemas.microsoft.com/appx/manifest/desktop/windows10/4')
        $ns.AddNamespace('desktop5', 'http://schemas.microsoft.com/appx/manifest/desktop/windows10/5')
        $ns.AddNamespace('desktop9', 'http://schemas.microsoft.com/appx/manifest/desktop/windows10/9')
        $extensions = $manifest.SelectSingleNode('/appx:Package/appx:Applications/appx:Application[@Id="Menu"]/appx:Extensions', $ns)
        $modernId = '41DF78C1-DBAB-470D-AD23-D80B9903EFAC'
        $classicId = 'B0BA487E-4110-4BEA-AF78-F77BCBDA2CF2'
        $classes = $extensions.SelectNodes('com:Extension[@Category="windows.comServer"]//com:SurrogateServer/com:Class', $ns)
        if ($classes.Count -ne 2 -or $classes.Id -notcontains $modernId -or $classes.Id -notcontains $classicId -or
            ($classes | Where-Object { $_.Path -ne '7-zip.dll' -or $_.ThreadingModel -ne 'STA' })) {
            throw 'Both packaged COM classes must use the STA menu DLL.'
        }
        $modern = $extensions.SelectNodes('desktop4:Extension[@Category="windows.fileExplorerContextMenus"]//desktop5:ItemType/desktop5:Verb', $ns)
        $classic = $extensions.SelectNodes('desktop9:Extension[@Category="windows.fileExplorerClassicContextMenuHandler"]//desktop9:ExtensionHandler', $ns)
        $drop = $extensions.SelectNodes('desktop9:Extension[@Category="windows.fileExplorerClassicDragDropContextMenuHandler"]//desktop9:ExtensionHandler', $ns)
        if ((($modern | ForEach-Object { $_.ParentNode.Type } | Sort-Object) -join ',') -ne '*,Directory' -or
            ($modern | Where-Object { $_.Clsid -ne $modernId })) {
            throw 'Modern file and directory registrations do not match the modern class.'
        }
        if ((($classic | ForEach-Object { $_.Type } | Sort-Object) -join ',') -ne '*,Directory,Folder' -or
            (($drop | ForEach-Object { $_.Type } | Sort-Object) -join ',') -ne 'Directory,Drive' -or
            (@($classic) + @($drop) | Where-Object { $_.Clsid -ne $classicId })) {
            throw 'Native context menu and right-drag registrations do not match the classic class.'
        }
        Write-Output 'PASS: separate packaged menu identities, file/folder handlers and right-drag targets'
    } finally { $archive.Dispose() }
    foreach ($name in '7-Zip-Menu-x64.msix','7-Zip-Menu.cer','7-Zip-Menu-x64-Setup.exe') {
        Copy-Item -LiteralPath (Join-Path $dist $name) -Destination $temp
    }
    $msi = Join-Path $temp '7-Zip-Menu-x64.msi'
    Expect-Rejection { Assert-ReleaseBundle $temp } 'Missing bundle file'
    [IO.File]::WriteAllText($msi, 'unsigned fixture')
    Expect-Rejection { Assert-ReleaseBundle $temp } 'Signature validation failed|corrupt|invalid|损坏|无效'
    Copy-Item -LiteralPath (Join-Path $dist '7-Zip-Menu-x64.msi') -Destination $msi -Force
    $setup = Join-Path $temp '7-Zip-Menu-x64-Setup.exe'
    Remove-Item -LiteralPath $setup
    Expect-Rejection { Assert-ReleaseBundle $temp } 'Missing bundle file'
    if ($OldSetup) {
        Copy-Item -LiteralPath $OldSetup -Destination $setup
        Expect-Rejection { Assert-ReleaseBundle $temp } 'embedded MSIX differs'
    }
    Copy-Item -LiteralPath (Join-Path $dist '7-Zip-Menu-x64-Setup.exe') -Destination $setup -Force
    $cert = Join-Path $temp '7-Zip-Menu.cer'
    [IO.File]::WriteAllBytes($cert, ([IO.File]::ReadAllBytes($cert) + [byte]0))
    Expect-Rejection { Assert-ReleaseBundle $temp } 'embedded certificate differs'
    Copy-Item -LiteralPath (Join-Path $dist '7-Zip-Menu.cer') -Destination $cert -Force
    $package = Join-Path $temp '7-Zip-Menu-x64.msix'
    $bytes = [IO.File]::ReadAllBytes($package)
    $bytes[64] = $bytes[64] -bxor 1
    [IO.File]::WriteAllBytes($package, $bytes)
    Expect-Rejection { Assert-ReleaseBundle $temp } 'Signature validation failed|corrupt|invalid|损坏|无效'

    # A clean build host need not trust a self-signed release certificate.
    # Use a temporary personal-store key; never add it to any trust store.
    $testCert = New-SelfSignedCertificate -Type CodeSigningCert -Subject ('CN=SevenZip Contract ' + [guid]::NewGuid()) `
        -CertStoreLocation Cert:\CurrentUser\My -KeyAlgorithm RSA -KeyLength 2048 -KeyExportPolicy NonExportable -NotAfter (Get-Date).AddDays(1)
    $untrustedExe = Join-Path $temp 'untrusted-signer.exe'
    Copy-Item -LiteralPath (Join-Path $dist '7-Zip-Menu-x64-Setup.exe') -Destination $untrustedExe
    & signtool sign /fd SHA256 /s My /sha1 $testCert.Thumbprint $untrustedExe | Out-Null
    if ($LASTEXITCODE) { throw 'Could not sign temporary test executable.' }
    if ([SevenZip.BundleResources]::VerifySignature($untrustedExe) -ne [Convert]::ToInt32('800B0109', 16)) {
        throw 'Expected the test signer to be untrusted.'
    }
    Assert-BundleSignature $untrustedExe $testCert.Thumbprint $false
    Write-Output 'PASS: pinned self-signed certificate works without importing machine trust'
    Expect-Rejection { Assert-BundleSignature $untrustedExe $testCert.Thumbprint $true } 'timestamp is required'
    $bytes = [IO.File]::ReadAllBytes($untrustedExe)
    $bytes[64] = $bytes[64] -bxor 1
    [IO.File]::WriteAllBytes($untrustedExe, $bytes)
    Expect-Rejection { Assert-BundleSignature $untrustedExe $testCert.Thumbprint $false } 'Signature validation failed'

    $sourceRepo = Join-Path $temp 'source-fixture'
    & git init --quiet $sourceRepo
    if ($LASTEXITCODE) { throw 'Cannot create isolated provenance fixture.' }
    [void][IO.Directory]::CreateDirectory((Join-Path $sourceRepo 'CPP'))
    $sourceFile = Join-Path $sourceRepo 'CPP\fixture.cpp'
    Set-Content -LiteralPath $sourceFile -Value 'before build' -Encoding ascii
    $extraSource = Join-Path $sourceRepo 'CPP\fixture_extra.cpp'
    Set-Content -LiteralPath $extraSource -Value 'extra input' -Encoding ascii
    $inputs = @(Get-BuildInputs $sourceRepo)
    [Array]::Reverse($inputs)
    Assert-BuildInputs $sourceRepo $inputs
    Write-Output 'PASS: build provenance accepts records in any order'
    Expect-Rejection { Assert-BuildInputs $sourceRepo @($inputs[0], $inputs[0]) } 'Duplicate build input'
    Expect-Rejection { Assert-BuildInputs $sourceRepo @($inputs[0]) } 'Build inputs changed'

    # 在有父 Git 仓库的目录中解包也必须使用快照记录。
    $snapshotParent = Join-Path $temp 'snapshot-parent'
    & git init --quiet $snapshotParent
    if ($LASTEXITCODE) { throw 'Cannot create snapshot parent fixture.' }
    & git -C $snapshotParent -c user.name=Contract -c user.email=contract@example.invalid commit --allow-empty --quiet -m fixture
    if ($LASTEXITCODE) { throw 'Cannot commit snapshot parent fixture.' }
    $snapshot = Join-Path $snapshotParent 'snapshot'
    [void][IO.Directory]::CreateDirectory((Join-Path $snapshot 'CPP'))
    Copy-Item -LiteralPath $sourceFile,$extraSource -Destination (Join-Path $snapshot 'CPP')
    $origin = '1234567890abcdef1234567890abcdef12345678'
    @{ BaseCommit = $origin; WorkingTreeDirty = $false; Inputs = $inputs } | ConvertTo-Json -Depth 5 |
        Set-Content -LiteralPath (Join-Path $snapshot 'BUILD-INFO.json') -Encoding utf8
    $generated = Join-Path $snapshot 'CPP\x64'
    [void][IO.Directory]::CreateDirectory($generated)
    Set-Content -LiteralPath (Join-Path $generated 'generated.dll') -Value 'ignored output'
    Assert-BuildInputs $snapshot $inputs
    $identity = Get-BuildSourceIdentity $snapshot @(Get-BuildInputs $snapshot)
    if ($identity.BaseCommit -ne $origin -or $identity.SourceKind -ne 'Snapshot' -or
        $identity.SnapshotModified -or $identity.WorkingTreeDirty) { throw 'Unchanged snapshot lost its provenance.' }
    Set-Content -LiteralPath (Join-Path $snapshot 'CPP\new.cpp') -Value 'another build input' -Encoding ascii
    $identity = Get-BuildSourceIdentity $snapshot @(Get-BuildInputs $snapshot)
    if ($identity.BaseCommit -ne $origin -or !$identity.SnapshotModified -or !$identity.WorkingTreeDirty) {
        throw 'Modified snapshot did not retain its origin or report the change.'
    }
    Write-Output 'PASS: snapshot preserves its original commit and identifies changed inputs'

    Remove-Item -LiteralPath $extraSource
    Expect-Rejection { Assert-BuildInputs $sourceRepo $inputs } 'Build inputs changed'
    Set-Content -LiteralPath $extraSource -Value 'extra input' -Encoding ascii
    Set-Content -LiteralPath $sourceFile -Value 'changed after build' -Encoding ascii
    Expect-Rejection { Assert-BuildInputs $sourceRepo $inputs } 'Build inputs changed'


    Set-Content -LiteralPath $sourceFile -Value 'before build' -Encoding ascii
    $sourceBundle = Join-Path $temp 'source-bundle'
    [void][IO.Directory]::CreateDirectory($sourceBundle)
    foreach ($name in Get-BundleArtifactNames) {
        Copy-Item -LiteralPath (Join-Path $dist $name) -Destination $sourceBundle
    }
    $buildRecord = Get-Content -LiteralPath (Join-Path $dist 'BuildInfo.json') -Raw | ConvertFrom-Json
    $buildRecord.Inputs = $inputs
    $buildRecordPath = Join-Path $sourceBundle 'BuildInfo.json'
    $version = (Get-PackageIdentity (Join-Path $sourceBundle '7-Zip-Menu-x64.msix')).Version
    & git -C $sourceRepo add CPP
    if ($LASTEXITCODE) { throw 'Cannot stage fixture.' }
    & git -C $sourceRepo -c user.name=Contract -c user.email=contract@example.invalid commit --quiet -m fixture
    if ($LASTEXITCODE) { throw 'Cannot commit fixture.' }
    $buildRecord.BaseCommit = & git -C $sourceRepo rev-parse HEAD
    $buildRecord.SourceKind = 'Git'
    $buildRecord.WorkingTreeDirty = $true
    Expect-Rejection { Assert-ReleaseSource $sourceRepo $buildRecord } 'Dirty build'
    $buildRecord.WorkingTreeDirty = $false
    $buildRecord.SourceKind = 'Snapshot'
    Expect-Rejection { Assert-ReleaseSource $sourceRepo $buildRecord } 'Git checkout'
    $buildRecord.SourceKind = 'Git'
    $commit = $buildRecord.BaseCommit
    $buildRecord.BaseCommit = '0' * 40
    Expect-Rejection { Assert-ReleaseSource $sourceRepo $buildRecord } 'differs from HEAD'
    $buildRecord.BaseCommit = $commit
    $localFile = Join-Path $sourceRepo '7z2606-src.7z'
    Set-Content -LiteralPath $localFile -Value 'private fixture' -Encoding ascii
    if ('7z2606-src.7z' -in @(Get-ProjectSourceFiles $sourceRepo -TrackedOnly)) { throw 'Untracked source leaked.' }
    Expect-Rejection { Assert-ReleaseSource $sourceRepo $buildRecord } 'Dirty checkout'
    Add-Content -LiteralPath (Join-Path $sourceRepo '.git\info\exclude') -Value '7z2606-src.7z' -Encoding ascii
    $savedRecord = $buildRecord | ConvertTo-Json -Depth 5
    $savedRecord | Set-Content -LiteralPath $buildRecordPath -Encoding utf8
    Write-SourceArchive $sourceRepo $sourceBundle (Join-Path $temp 'valid-source.zip') -Version $version
    $cleanZip = [IO.Compression.ZipFile]::OpenRead((Join-Path $temp 'valid-source.zip'))
    try {
        if ($cleanZip.GetEntry('7z2606-src.7z') -or $cleanZip.Entries.Count -ne 3) { throw 'Unexpected ZIP contents.' }
    } finally { $cleanZip.Dispose() }
    $savedOutputs = $buildRecord.Outputs
    $buildRecord.Outputs = @()
    Expect-Rejection { Assert-BuildOutputRecord $buildRecord $sourceBundle $version } 'Missing build output record'
    $buildRecord.Outputs = @($savedOutputs[0], $savedOutputs[0])
    Expect-Rejection { Assert-BuildOutputRecord $buildRecord $sourceBundle $version } 'duplicate or invalid build output record'
    $msiPath = Join-Path $sourceBundle '7-Zip-Menu-x64.msi'
    $msiBytes = [IO.File]::ReadAllBytes($msiPath)
    try {
        [IO.File]::WriteAllBytes($msiPath, [byte[]]@(0))
        $buildRecord = $savedRecord | ConvertFrom-Json
        Expect-Rejection { Assert-BuildOutputRecord $buildRecord $sourceBundle $version } 'Build provenance does not match bundle'
    } finally { [IO.File]::WriteAllBytes($msiPath, $msiBytes) }
    $buildRecord = $savedRecord | ConvertFrom-Json
    $buildRecord.Version = '0.0.0.0'
    Expect-Rejection { Assert-BuildOutputRecord $buildRecord $sourceBundle $version } 'Build record version differs'
    $buildRecord = $savedRecord | ConvertFrom-Json
    $buildRecord.Runtime[0].Sha256 = '0' * 64
    Expect-Rejection { Assert-BuildOutputRecord $buildRecord $sourceBundle $version } 'Runtime provenance does not match'

    $buildSnapshot = Join-Path $temp 'build-snapshot'
    Copy-BuildInputSnapshot $sourceRepo $buildSnapshot $inputs
    Set-Content -LiteralPath $sourceFile -Value 'edit after snapshot' -Encoding ascii
    if ((Get-FileHash -LiteralPath (Join-Path $buildSnapshot 'CPP/fixture.cpp')).Hash -ne ($inputs | Where-Object Path -EQ 'CPP/fixture.cpp').Sha256) {
        throw 'Build snapshot changed with the source tree.'
    }
    Expect-Rejection { Copy-BuildInputSnapshot $sourceRepo (Join-Path $temp 'changed-build-snapshot') $inputs } 'Build inputs changed while preparing'
    Set-Content -LiteralPath $sourceFile -Value 'before build' -Encoding ascii
    $rejectedZip = Join-Path $temp 'changed-source.zip'
    Expect-Rejection {
        $enumerateSource = (Get-Command Get-ProjectSourceFiles).ScriptBlock
        function Get-ProjectSourceFiles([string]$Repo, [switch]$TrackedOnly) {
            $paths = @(& $enumerateSource $Repo -TrackedOnly:$TrackedOnly)
            Set-Content -LiteralPath $sourceFile -Value 'changed while archiving' -Encoding ascii
            $paths
        }
        Write-SourceArchive $sourceRepo $sourceBundle $rejectedZip -Version $version
    } 'Build inputs changed: CPP/fixture.cpp'
    if ((Test-Path -LiteralPath $rejectedZip) -or (Get-ChildItem -LiteralPath $temp -Filter 'changed-source.zip.*.tmp')) {
        throw 'A rejected source archive must not be left in the output directory.'
    }
    Write-Output 'PASS: source changes during archiving cannot produce a mismatched ZIP'

    $recoveryRepo = Join-Path $temp 'recovery-fixture'
    $recoveryProject = Join-Path $recoveryRepo 'Windows11Menu'
    $releaseFixture = Join-Path $recoveryRepo 'release'
    $staged = Join-Path $temp 'staged'
    [void][IO.Directory]::CreateDirectory($recoveryProject)
    foreach ($name in 'Release.ps1','ReleasePublication.ps1','SourceProvenance.ps1','PackageValidation.ps1') {
        Copy-Item -LiteralPath (Join-Path $project $name) -Destination $recoveryProject
    }
    [void][IO.Directory]::CreateDirectory($releaseFixture)
    [void][IO.Directory]::CreateDirectory($staged)
    $releaseNames = 'fixture-src.zip','fixture-src.zip.sha256','fixture-win-x64.zip','fixture-win-x64.zip.sha256'
    $oldHashes = @{}
    $newHashes = @{}
    foreach ($name in $releaseNames) {
        $old = Join-Path $releaseFixture $name
        $new = Join-Path $staged $name
        Set-Content -LiteralPath $old -Value "old $name" -Encoding ascii
        Set-Content -LiteralPath $new -Value "new $name" -Encoding ascii
        $oldHashes[$name] = (Get-FileHash -LiteralPath $old).Hash
        $newHashes[$name] = (Get-FileHash -LiteralPath $new).Hash
    }
    Expect-Rejection { Publish-ArtifactSet $staged $releaseFixture 'fixture-win-x64' } 'Release already exists'
    foreach ($folder in $releaseFixture, $staged) {
        # 分别模拟备份旧文件失败和复制暂存文件失败。
        $share = if ($folder -eq $releaseFixture) { 'Read' } else { 'None' }
        $pattern = if ($folder -eq $releaseFixture) { '["“]Move["”]' } else { '["“]Copy["”]' }
        $lockedFile = [IO.File]::Open((Join-Path $folder $releaseNames[-1]), 'Open', 'Read', $share)
        try { Expect-Rejection { Publish-ArtifactSet $staged $releaseFixture 'fixture-win-x64' -Replace } $pattern }
        finally { $lockedFile.Dispose() }
        foreach ($name in $releaseNames) {
            if ((Get-FileHash -LiteralPath (Join-Path $releaseFixture $name)).Hash -ne $oldHashes[$name]) {
                throw "Publication failure changed old release file: $name"
            }
        }
        if (Get-ChildItem -LiteralPath $releaseFixture -Force -Directory) { throw 'Rollback left an unexpected backup.' }
    }
    Write-Output 'PASS: old release hashes survive locked old and staged files'


    $interruptScript = Join-Path $temp 'Interrupt-Publication.ps1'
    @'
param($Module, $Stage, $Destination, $Marker)
$ErrorActionPreference = 'Stop'
. $Module
$line = (Select-String -LiteralPath $Module -SimpleMatch $Marker | Select-Object -Last 1).LineNumber
$null = Set-PSBreakpoint -Script $Module -Line $line -Action { [Environment]::Exit(73) }
$null = Publish-ArtifactSet $Stage $Destination 'fixture-win-x64' -Replace
'@ | Set-Content -LiteralPath $interruptScript -Encoding ascii
    $shellExe = Join-Path $PSHOME $(if ($PSVersionTable.PSEdition -eq 'Desktop') { 'powershell.exe' } else { 'pwsh.exe' })
    $publicationModule = Join-Path $project 'ReleasePublication.ps1'
    $beforeInstall = "('new-' + " + '$item.Name)), (Join-Path $Destination'
    foreach ($marker in $beforeInstall, '[IO.Directory]::Move($pendingPath, $scratchPath)') {
        & $shellExe -NoProfile -ExecutionPolicy Bypass -File $interruptScript $publicationModule $staged $releaseFixture $marker
        if ($LASTEXITCODE -ne 73) { throw 'Test did not interrupt a child publisher.' }
        & $shellExe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $recoveryProject 'Release.ps1') -RecoverOnly
        if ($LASTEXITCODE) { throw 'Release recovery entry point failed without dist or project sources.' }
        if (Get-ChildItem -LiteralPath $releaseFixture -Force -Directory) { throw 'Recovery command left an unfinished transaction.' }
        Expect-Rejection { Publish-ArtifactSet $staged $releaseFixture 'fixture-win-x64' } 'Release already exists'
        foreach ($name in $releaseNames) {
            if ((Get-FileHash -LiteralPath (Join-Path $releaseFixture $name)).Hash -ne $oldHashes[$name]) {
                throw "Recovery did not restore old release file: $name"
            }
        }
        if (Get-ChildItem -LiteralPath $releaseFixture -Force -Directory) { throw 'Recovery left an unfinished transaction.' }
    }
    Write-Output 'PASS: next release restores old files after interruption before or after installing replacements'

    $distFixture = Join-Path $temp 'dist-fixture'
    [void][IO.Directory]::CreateDirectory($distFixture)
    $stale = '7-Zip-Menu-x64-Setup.exe'
    $stalePath = Join-Path $distFixture $stale
    Set-Content -LiteralPath $stalePath -Value 'old setup'
    $lock = [IO.File]::Open($stalePath, 'Open', 'Read', 'Read')
    try {
        Expect-Rejection { Publish-ArtifactSet $staged $distFixture 'dist' -Replace -Remove $stale } '["“]Move["”]'
    } finally { $lock.Dispose() }
    if (@(Get-ChildItem -LiteralPath $distFixture -Force).Count -ne 1) { throw 'Failed skip-setup publication changed dist.' }
    $null = Publish-ArtifactSet $staged $distFixture 'dist' -Replace -Remove $stale
    if ((Test-Path -LiteralPath $stalePath) -or @(Get-ChildItem -LiteralPath $distFixture -File).Count -ne $releaseNames.Count) {
        throw 'Skip-setup publication did not remove just the stale installer.'
    }
    Write-Output 'PASS: stale setup removal is part of the dist transaction'

    $null = Publish-ArtifactSet $staged $releaseFixture 'fixture-win-x64' -Replace
    foreach ($name in $releaseNames) {
        if ((Get-FileHash -LiteralPath (Join-Path $releaseFixture $name)).Hash -ne $newHashes[$name]) {
            throw "Publication did not install the new file: $name"
        }
    }
    Write-Output 'PASS: replacement installs a consistent set of release files'
} finally {
    if ($testCert) {
        Remove-Item -LiteralPath "Cert:\CurrentUser\My\$($testCert.Thumbprint)" -DeleteKey -Force
        $testCert.Dispose()
    }
    $resolved = [IO.Path]::GetFullPath($temp)
    if ((Split-Path $resolved -Parent) -eq [IO.Path]::GetTempPath().TrimEnd('\') -and
        (Split-Path $resolved -Leaf) -match '^SevenZip-release-test-[0-9a-f-]{36}$') {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
