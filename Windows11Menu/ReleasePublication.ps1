function Clear-ArtifactScratch {
    param([string]$Path)
    $dir = Get-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue
    if (!$dir) { return }
    if (!$dir.PSIsContainer -or ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected artifact staging path: $Path"
    }
    $files = @(Get-ChildItem -LiteralPath $Path -Force)
    foreach ($file in $files) {
        if ($file.PSIsContainer -or $file.Name -notmatch '^(?:plan\.json|(?:old|new)-[a-z0-9][a-z0-9_.-]*)$') {
            throw "Unexpected artifact staging entry: $($file.FullName)"
        }
    }
    foreach ($file in $files) { [IO.File]::Delete($file.FullName) }
    [IO.Directory]::Delete($Path)
}

function Assert-ArtifactPlan {
    param([object[]]$Plan)
    if (!$Plan.Count) { throw 'Empty artifact transaction plan.' }
    $names = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($item in $Plan) {
        if ($item.Name -isnot [string] -or $item.Name -notmatch '^[a-z0-9][a-z0-9_.-]*$' -or
            $item.Name.EndsWith('.') -or $item.HadOriginal -isnot [bool] -or $item.HasReplacement -isnot [bool] -or
            !$names.Add($item.Name)) { throw 'Invalid artifact transaction plan.' }
    }
}

function Restore-ArtifactSet {
    param([string]$Directory, [string]$Pending, [string]$Scratch)
    if (!(Test-Path -LiteralPath $Pending)) { return }
    try {
        $dir = Get-Item -LiteralPath $Pending -Force
        if (!$dir.PSIsContainer -or ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Unexpected artifact transaction path.'
        }
        $plan = (Get-Content -LiteralPath (Join-Path $Pending 'plan.json') -Raw | ConvertFrom-Json).Files
        Assert-ArtifactPlan $plan
        foreach ($item in $plan) {
            $target = Join-Path $Directory $item.Name
            $old = Join-Path $Pending ('old-' + $item.Name)
            $new = Join-Path $Pending ('new-' + $item.Name)
            $backupExists = [IO.File]::Exists($old)
            $targetExists = Test-Path -LiteralPath $target
            $installed = $item.HasReplacement -and ![IO.File]::Exists($new)
            # 根据文件所在位置判断替换进度，恢复过程中再次中断也能继续。
            if ($targetExists -and $installed -and ($backupExists -or !$item.HadOriginal)) {
                [IO.File]::Delete($target)
                $targetExists = $false
            }
            if ($backupExists) {
                [IO.File]::Move($old, $target)
            } elseif ($item.HadOriginal -and !$targetExists) {
                throw "Missing original artifact and backup: $($item.Name)"
            }
        }
        [IO.Directory]::Move($Pending, $Scratch)
    } catch {
        throw "Could not restore interrupted artifact publication. Backups are kept in $Pending. $($_.Exception.Message)"
    }
}

function Invoke-WithArtifactLock {
    param([string]$LockId, [string]$Label, [scriptblock]$LockedAction, [int]$WaitSeconds = 0)
    $mutex = [Threading.Mutex]::new($false, "Global\SevenZipRelease-$LockId")
    $locked = $false
    try {
        try { $locked = $mutex.WaitOne([TimeSpan]::FromSeconds($WaitSeconds)) }
        catch [Threading.AbandonedMutexException] { $locked = $true }
        if (!$locked) { throw "Another publication is in progress: $Label" }
        & $LockedAction
    } finally {
        if ($locked) { $mutex.ReleaseMutex() }
        $mutex.Dispose()
    }
}

function Invoke-InArtifactStore {
    param([string]$Directory, [string]$LockId, [string]$Label, [scriptblock]$Action)
    $wait = if ($Label -eq 'dist') { 30 } else { 0 }
    Invoke-WithArtifactLock $LockId $Label {
        $scratch = Join-Path $Directory ('.scratch-' + $LockId)
        $pending = Join-Path $Directory ('.pending-' + $LockId)
        # 暂存目录只保存准备中的文件或已结束事务的残留；待恢复目录不能直接清理。
        Clear-ArtifactScratch $scratch
        Restore-ArtifactSet $Directory $pending $scratch
        Clear-ArtifactScratch $scratch
        try { & $Action $pending $scratch }
        finally {
            try { Clear-ArtifactScratch $scratch }
            catch { Write-Warning "Could not clean up artifact staging: $($_.Exception.Message)" }
        }
    } -WaitSeconds $wait
}

function Invoke-WithArtifactStore {
    param([string]$StoreDirectory, [string]$SetId, [scriptblock]$Action)
    $StoreDirectory = [IO.Path]::GetFullPath($StoreDirectory).TrimEnd('\')
    $bytes = [Text.Encoding]::UTF8.GetBytes(($StoreDirectory + '|' + $SetId).ToUpperInvariant())
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $lockId = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-', '') }
    finally { $sha.Dispose() }
    [void][IO.Directory]::CreateDirectory($StoreDirectory)
    Invoke-InArtifactStore $StoreDirectory $lockId $SetId $Action
}

function Restore-ArtifactStore {
    param([string]$Directory)
    if (!(Test-Path -LiteralPath $Directory -PathType Container)) { return }
    $ids = @(Get-ChildItem -LiteralPath $Directory -Force -Directory | ForEach-Object {
        if ($_.Name -match '^\.(?:pending|scratch)-([0-9A-F]{64})$') { $Matches[1].ToUpperInvariant() }
    } | Sort-Object -Unique)
    foreach ($lockId in $ids) { Invoke-InArtifactStore $Directory $lockId $lockId {} }
}

function Publish-ArtifactSet {
    param([string]$Output, [string]$Destination, [string]$Key,
        [switch]$Replace, [string[]]$Remove = @())

    Invoke-WithArtifactStore $Destination $Key {
        param($pendingPath, $scratchPath)
        $files = @(Get-ChildItem -LiteralPath $Output -File)
        $plan = @(foreach ($basename in @($files.Name) + $Remove) {
            $target = Join-Path $Destination $basename
            $present = Test-Path -LiteralPath $target
            if ($present) {
                if (!$Replace) { throw "Release already exists: $basename. Use a new version, or explicitly pass -Replace." }
                if (!(Test-Path -LiteralPath $target -PathType Leaf)) { throw "Artifact target is not a file: $target" }
            }
            [pscustomobject]@{Name = $basename; HadOriginal = $present; HasReplacement = ($basename -notin $Remove)}
        })
        Assert-ArtifactPlan $plan
        [void][IO.Directory]::CreateDirectory($scratchPath)
        foreach ($file in $files) {
            [IO.File]::Copy($file.FullName, (Join-Path $scratchPath ('new-' + $file.Name)))
        }
        $journal = @{ Files = $plan } | ConvertTo-Json -Depth 3
        [IO.File]::WriteAllText((Join-Path $scratchPath 'plan.json'), $journal)
        [IO.Directory]::Move($scratchPath, $pendingPath)
        try {
            foreach ($item in $plan) {
                if ($item.HadOriginal) {
                    [IO.File]::Move((Join-Path $Destination $item.Name), (Join-Path $pendingPath ('old-' + $item.Name)))
                }
            }
            foreach ($item in $plan) {
                if ($item.HasReplacement) {
                    [IO.File]::Move((Join-Path $pendingPath ('new-' + $item.Name)), (Join-Path $Destination $item.Name))
                }
            }
            # 重命名成功才算完成；从此备份不再用于恢复。
            [IO.Directory]::Move($pendingPath, $scratchPath)
        } catch {
            $failure = $_
            try { Restore-ArtifactSet $Destination $pendingPath $scratchPath }
            catch { throw "Artifact publication failed: $($failure.Exception.Message). $($_.Exception.Message)" }
            throw $failure
        }
        foreach ($file in $files) { Get-Item -LiteralPath (Join-Path $Destination $file.Name) }
    }
}
