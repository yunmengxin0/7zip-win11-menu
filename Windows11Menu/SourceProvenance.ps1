function Get-ProjectSourceFiles {
    param([string]$Repo, [switch]$TrackedOnly)
    $root = (Get-Item -LiteralPath $Repo).FullName.TrimEnd('\')
    $snapshot = Join-Path $root 'BUILD-INFO.json'
    if (!(Test-Path -LiteralPath (Join-Path $root '.git')) -and (Test-Path -LiteralPath $snapshot -PathType Leaf)) {
        # 源码包不依赖 Git；排除项目的构建产物、本地配置和旧来源记录。
        $pending = [Collections.Generic.Stack[string]]::new()
        $pending.Push($root)
        $files = @(while ($pending.Count -gt 0) {
            foreach ($item in Get-ChildItem -LiteralPath $pending.Pop() -Force -ErrorAction Stop) {
                $relative = $item.FullName.Substring($root.Length + 1).Replace('\', '/')
                if ($relative -match '^(?:\.git|release|Windows11Menu/dist|BUILD-INFO\.json)(?:/|$)' -or
                    $relative -match '(?:^|/)(?:x64|\.vs)(?:/|$)' -or
                    $relative -match '\.(?:obj|pdb|ilk|exp|pfx|p12|key|pvk|msix|cer)$') { continue }
                if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                    throw "Unexpected link in source snapshot: $relative"
                }
                if ($item.PSIsContainer) { $pending.Push($item.FullName) }
                else { $relative }
            }
        })
    } elseif (Test-Path -LiteralPath (Join-Path $root '.git')) {
        $options = @(if (!$TrackedOnly) { '--others'; '--exclude-standard' })
        $tracked = @(& git -C $root -c core.quotepath=false ls-files --cached @options)
        if ($LASTEXITCODE) { throw 'Cannot enumerate the source tree.' }
        $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
        $files = @($tracked | Where-Object { $seen.Add($_) -and (Test-Path -LiteralPath (Join-Path $root $_) -PathType Leaf) })
    } else {
        throw 'Source root must contain .git or BUILD-INFO.json.'
    }
    [Array]::Sort($files, [StringComparer]::Ordinal)
    $files
}

function Test-BuildInputPath {
    param([string]$Path)
    $Path -match '^(Asm|C|CPP|Windows11Menu)/' -and $Path -notmatch '\.md$'
}

function Get-BuildInputs {
    param([string]$Repo)
    @(Get-ProjectSourceFiles $Repo | Where-Object { Test-BuildInputPath $_ } | ForEach-Object {
        [pscustomobject]@{ Path = $_; Sha256 = (Get-FileHash -LiteralPath (Join-Path $Repo $_) -Algorithm SHA256).Hash }
    })
}

function Compare-BuildInputs {
    param([object[]]$Actual, [object[]]$Inputs)
    $expected = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::Ordinal)
    foreach ($entry in $Inputs) {
        if ($entry.Path -isnot [string] -or !$entry.Path -or $entry.Sha256 -notmatch '^[0-9a-fA-F]{64}$') {
            throw 'Invalid build input record.'
        }
        if ($expected.ContainsKey($entry.Path)) { throw "Duplicate build input: $($entry.Path)" }
        $expected.Add($entry.Path, $entry.Sha256)
    }
    foreach ($entry in $Actual) {
        $hash = $null
        if (!$expected.TryGetValue($entry.Path, [ref]$hash) -or $entry.Sha256 -ne $hash) {
            return $entry.Path
        }
        [void]$expected.Remove($entry.Path)
    }
    if ($expected.Count) { return ($expected.Keys | Select-Object -First 1) }
}

function Assert-BuildInputs {
    param([string]$Repo, [object[]]$Inputs)
    $difference = Compare-BuildInputs -Actual @(Get-BuildInputs $Repo) -Inputs $Inputs
    if ($difference) { throw "Build inputs changed: $difference. Rebuild before release." }
}

function Copy-BuildInputSnapshot {
    param([string]$Repo, [string]$Destination, [object[]]$Inputs)
    foreach ($inputFile in $Inputs) {
        $target = Join-Path $Destination $inputFile.Path
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
        [IO.File]::Copy((Join-Path $Repo $inputFile.Path), $target)
        if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $inputFile.Sha256) {
            throw "Build inputs changed while preparing the snapshot: $($inputFile.Path). Retry the build."
        }
    }
}

function Get-BuildSourceIdentity {
    param([string]$Repo, [object[]]$Inputs)
    $snapshot = Join-Path $Repo 'BUILD-INFO.json'
    if (!(Test-Path -LiteralPath (Join-Path $Repo '.git')) -and (Test-Path -LiteralPath $snapshot -PathType Leaf)) {
        $origin = Get-Content -LiteralPath $snapshot -Raw | ConvertFrom-Json
        if ($origin.BaseCommit -notmatch '^(?:[0-9a-fA-F]{40}|[0-9a-fA-F]{64})$' -or
            $origin.WorkingTreeDirty -isnot [bool] -or !$origin.Inputs) {
            throw 'Invalid source snapshot provenance in BUILD-INFO.json.'
        }
        $modified = [bool](Compare-BuildInputs -Actual $Inputs -Inputs $origin.Inputs)
        return [ordered]@{ BaseCommit = $origin.BaseCommit; WorkingTreeDirty = ($origin.WorkingTreeDirty -or $modified);
            SourceKind = 'Snapshot'; SnapshotModified = $modified }
    }
    $commit = & git -C $Repo rev-parse HEAD
    if ($LASTEXITCODE) { throw 'Cannot read source commit.' }
    $status = @(& git -C $Repo status --porcelain --untracked-files=all)
    if ($LASTEXITCODE) { throw 'Cannot read source working tree status.' }
    [ordered]@{ BaseCommit = $commit; WorkingTreeDirty = ($status.Count -gt 0); SourceKind = 'Git' }
}

function Assert-BuildOutputRecord {
    param($Info, [string]$Bundle, [version]$Version)
    if ($Info.Version -isnot [string] -or $Info.Version -cne $Version.ToString(4)) {
        throw "Build record version differs from the release version $Version."
    }
    if ($Info.BaseCommit -isnot [string] -or $Info.BaseCommit -notmatch '^(?:[0-9a-fA-F]{40}|[0-9a-fA-F]{64})$' -or
        $Info.WorkingTreeDirty -isnot [bool] -or !$Info.Inputs) {
        throw 'Incomplete build source identity.'
    }
    $names = @(Get-BundleArtifactNames)
    $expected = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($name in $names) { [void]$expected.Add($name) }
    foreach ($output in $Info.Outputs) {
        if ($output.Name -isnot [string] -or !$expected.Remove($output.Name) -or
            $output.Sha256 -isnot [string] -or $output.Sha256 -notmatch '^[0-9a-fA-F]{64}$') {
            throw "Unexpected, duplicate or invalid build output record: $($output.Name)"
        }
        if ((Get-FileHash -LiteralPath (Join-Path $Bundle $output.Name) -Algorithm SHA256).Hash -ne $output.Sha256) {
            throw "Build provenance does not match bundle: $($output.Name)"
        }
    }
    if ($expected.Count) { throw "Missing build output record: $($expected -join ', ')" }
    if (!$Info.Runtime) { throw 'Missing runtime provenance. Rebuild before release.' }
    $msix = [IO.Compression.ZipFile]::OpenRead((Join-Path $Bundle '7-Zip-Menu-x64.msix'))
    try {
        $runtimeNames = @(Get-RuntimeRootFiles)
        $actualRuntime = @(foreach ($entry in $msix.Entries) {
            if ($entry.FullName -notin $runtimeNames -and ($entry.FullName -notmatch '^Lang/' -or $entry.FullName.EndsWith('/'))) { continue }
            $stream = $entry.Open()
            try { [pscustomobject]@{ Path = $entry.FullName; Sha256 = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash } }
            finally { $stream.Dispose() }
        })
        foreach ($name in $runtimeNames) {
            if ($name -cnotin $actualRuntime.Path) { throw "Missing runtime file in MSIX: $name" }
        }
        $difference = Compare-BuildInputs -Actual $actualRuntime -Inputs $Info.Runtime
        if ($difference) { throw "Runtime provenance does not match MSIX: $difference" }
    } finally { $msix.Dispose() }
}

function Assert-ReleaseSource {
    param([string]$Repo, $Info)
    if ($Info.WorkingTreeDirty -isnot [bool] -or $Info.WorkingTreeDirty) {
        throw 'Dirty build cannot be published. Rebuild from a clean commit.'
    }
    if ($Info.SourceKind -ne 'Git' -or !(Test-Path -LiteralPath (Join-Path $Repo '.git')) -or
        (Test-Path -LiteralPath (Join-Path $Repo 'BUILD-INFO.json'))) {
        throw 'Official release requires a Git checkout and a Git build.'
    }
    $current = Get-BuildSourceIdentity -Repo $Repo
    if ($current.BaseCommit -cne $Info.BaseCommit) { throw 'Build commit differs from HEAD.' }
    if ($current.WorkingTreeDirty) { throw 'Dirty checkout cannot be published.' }
}

function Write-SourceArchive {
    param([string]$Repo, [string]$Bundle, [string]$Destination, [Parameter(Mandatory)][version]$Version, [switch]$Candidate)
    $buildFile = Join-Path $Bundle 'BuildInfo.json'
    if (!$Candidate) {
        Assert-ReleaseSource $Repo (Get-Content -LiteralPath $buildFile -Raw | ConvertFrom-Json)
    }
    $files = @(Get-ProjectSourceFiles $Repo -TrackedOnly:(!$Candidate))
    $archiveTemp = "$Destination.$([guid]::NewGuid()).tmp"
    try {
        $archive = [IO.Compression.ZipFile]::Open($archiveTemp, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($relative in $files) {
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,
                    (Join-Path $Repo $relative), $relative.Replace('\', '/'), [IO.Compression.CompressionLevel]::Optimal)
            }
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $buildFile, 'BUILD-INFO.json')
        } finally { $archive.Dispose() }

        # 校验从 ZIP 读出的字节；源码树上的后续编辑不会改变校验结果。
        $archive = [IO.Compression.ZipFile]::OpenRead($archiveTemp)
        try {
            $reader = [IO.StreamReader]::new($archive.GetEntry('BUILD-INFO.json').Open())
            try { $info = $reader.ReadToEnd() | ConvertFrom-Json }
            finally { $reader.Dispose() }
            $actual = @(foreach ($entry in $archive.Entries) {
                if (!(Test-BuildInputPath $entry.FullName)) { continue }
                $stream = $entry.Open()
                try { [pscustomobject]@{ Path = $entry.FullName; Sha256 = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash } }
                finally { $stream.Dispose() }
            })
            $difference = Compare-BuildInputs -Actual $actual -Inputs $info.Inputs
            if ($difference) { throw "Build inputs changed: $difference. Rebuild before release." }
            Assert-BuildOutputRecord -Info $info -Bundle $Bundle -Version $Version
            if (!$Candidate) { Assert-ReleaseSource $Repo $info }
        } finally { $archive.Dispose() }
        [IO.File]::Move($archiveTemp, $Destination)
    } finally { [IO.File]::Delete($archiveTemp) }
}

function Assert-NativeMenu {
    param([string]$Repo)
    # Pin the classic menu to the two files in the 7-Zip 26.06 source archive.
    $nativeFiles = @{
        'ContextMenu.cpp' = '004070A218EB4C9BA4B9A55CF4D52C562887E83C7956E07E8376EE083F080D83'
        'ContextMenu.h' = '57929076D723185B8C8F0A2F5A7EA38D7AB1D5BFBF47097E1F993CBF7AA5E418'
    }
    foreach ($name in $nativeFiles.Keys) {
        $file = Join-Path $Repo "CPP\7zip\UI\Explorer\$name"
        if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $nativeFiles[$name]) {
            throw "Native menu differs from upstream 7-Zip 26.06: $name"
        }
    }
}
