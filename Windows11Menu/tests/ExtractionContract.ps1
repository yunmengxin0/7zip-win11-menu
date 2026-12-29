param(
    [Parameter(Mandatory)][string]$Runtime,
    [Parameter(Mandatory)][string]$MenuTest
)
$ErrorActionPreference = 'Stop'
$gui = Join-Path $Runtime '7zG.exe'
$dll = Join-Path $Runtime '7-zip.dll'
$work = Join-Path $Runtime ('解压 验证-' + [guid]::NewGuid())
$source = Join-Path $work '输入'
$name = '项目 1.2'
$leaf = '子目录\中文 文件.bin'
$file = Join-Path (Join-Path $source $name) $leaf
[void][IO.Directory]::CreateDirectory((Split-Path $file -Parent))
[IO.File]::WriteAllBytes($file, [byte[]](0..255))
$hash = (Get-FileHash -LiteralPath $file).Hash

function Assert-ExtractedFile([string]$Path) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf) -or (Get-FileHash -LiteralPath $Path).Hash -ne $hash) {
        throw "解压文件缺失或内容不一致 $Path"
    }
}

function Wait-Extraction([Diagnostics.Process]$Process, [int]$Expected = 0) {
    # Windows PowerShell 5.1 的 WaitForExit(超时) 需要先打开句柄才能读取退出码。
    [void]$Process.Handle
    if (!$Process.WaitForExit(30000)) {
        $Process.Kill()
        throw '测试解压进程超时'
    }
    if ($Process.ExitCode -ne $Expected) { throw "解压退出码为 $($Process.ExitCode)，预期 $Expected" }
}

function Invoke-Extraction([string]$Archive, [string]$Destination, [string]$Options = '', [int]$Expected = 0) {
    $arguments = 'x -y -o"{0}" {1} -- "{2}"' -f $Destination, $Options, $Archive
    $process = Start-Process -FilePath $gui -ArgumentList $arguments -WindowStyle Hidden -PassThru
    Wait-Extraction $process $Expected
}

function New-GzipFixture([string]$Path, [byte[]]$Data) {
    $fileStream = [IO.File]::Open($Path, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write)
    try {
        $stream = [IO.Compression.GZipStream]::new($fileStream, [IO.Compression.CompressionMode]::Compress)
        try { $stream.Write($Data, 0, $Data.Length) } finally { $stream.Dispose() }
    } finally { $fileStream.Dispose() }
}

# 使用另一套 TAR 实现生成真实压缩包，避免测试依赖已安装的 7-Zip。
$formats = [ordered]@{
    'tar.gz' = 'gzip'; 'tgz' = 'gzip'; 'tar.xz' = 'xz'; 'txz' = 'xz'
    'tar.bz2' = 'bzip2'; 'tbz2' = 'bzip2'; 'tar.zst' = 'zstd'; 'tzst' = 'zstd'; 'tar.lzma' = 'lzma'
    'tbz' = 'bzip2'; 'tb2' = 'bzip2'; 'tlz' = 'lzma'
    'tar.gzip' = 'gzip'; 'tar.bzip2' = 'bzip2'; 'tar.zstd' = 'zstd'
}
foreach ($ext in $formats.Keys) {
    $dir = Join-Path $work $ext
    [void][IO.Directory]::CreateDirectory($dir)
    $arc = Join-Path $dir "$name.$($ext.ToUpperInvariant())"
    # 菜单用例不带同名根目录，确保“当前位置”和“解压到”选错目标时能被识别。
    if ($ext -in 'tar.gz','tgz','tar.xz') {
        & tar.exe "--$($formats[$ext])" -cf $arc -C (Join-Path $source $name) '子目录'
    } else {
        & tar.exe "--$($formats[$ext])" -cf $arc -C $source $name
    }
    if ($LASTEXITCODE) { throw "创建样本失败 $ext" }
    $before = (Get-FileHash -LiteralPath $arc).Hash
    # 使用相互独立的目标，防止一个菜单的成功输出掩盖另一个菜单未执行。
    $actions = @('modern', 'classic')
    if ($ext -eq 'tar.xz') { $actions += 'here' }
    foreach ($action in $actions) {
        $target = Join-Path $dir $action
        [void][IO.Directory]::CreateDirectory($target)
        $copy = Join-Path $target (Split-Path $arc -Leaf)
        Copy-Item -LiteralPath $arc -Destination $copy
        # 原版传统菜单只去掉最后一层扩展名，保留 .TAR 目录名及其大小写。
        $out = if ($action -eq 'here') { $target }
            elseif ($action -eq 'classic') { Join-Path $target ([IO.Path]::GetFileNameWithoutExtension($copy)) }
            else { Join-Path $target $name }
        if ($action -eq 'classic' -and $ext -like 'tar.*' -and $ext -notin 'tar.gz','tar.xz') {
            # 这些样本含有原始根目录，与目标 .TAR 目录不同名。
            $out = Join-Path $out $name
        }
        & $MenuTest --dll $dll $copy $name $action
        if ($LASTEXITCODE) { throw "菜单调用失败 $action $ext" }
        # 菜单等到子进程读完文件列表便返回。只等待本次隔离目录内的解压程序。
        Get-Process -Name 7zG -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $gui } |
            Wait-Process -Timeout 30
        Assert-ExtractedFile (Join-Path $out $leaf)
        if ($before -ne (Get-FileHash -LiteralPath $copy).Hash) { throw "原包被改动 $action $ext" }
    }
    if ($before -ne (Get-FileHash -LiteralPath $arc).Hash -or
        @(Get-ChildItem -LiteralPath $dir -Recurse -File -Filter '*.tar').Count) {
        throw "压缩包被更改或存在中间 TAR 文件 $ext"
    }
}
Write-Output '通过：两套菜单各自实际解压全部十五种复合后缀、解压到当前位置、中文路径和同名目录去重'

$archive = Join-Path $work "tar.gz\$name.TAR.GZ"
$output = Join-Path $work '其他目标'
Invoke-Extraction $archive $output
$written = Join-Path $output $leaf
Assert-ExtractedFile $written
[IO.File]::WriteAllText($written, '原有文件')
Invoke-Extraction $archive $output '-aos'
if ([IO.File]::ReadAllText($written) -ne '原有文件') { throw '跳过重名文件失效' }
Invoke-Extraction $archive $output '-aoa'
Assert-ExtractedFile $written

$single = Join-Path $work '普通.gz'
New-GzipFixture $single ([IO.File]::ReadAllBytes($file))
$zip = Join-Path $work '单层.zip'
& (Join-Path $Runtime '7z.exe') a -tzip -y -- $zip $archive | Out-Null
if ($LASTEXITCODE) { throw '创建 ZIP 样本失败' }
$batch = Join-Path $work '批量'
Invoke-Extraction $archive (Join-Path $batch '*') ('-spe -ai!"{0}" -ai!"{1}"' -f $single, $zip)
Assert-ExtractedFile (Join-Path (Join-Path $batch $name) $leaf)
Assert-ExtractedFile (Join-Path $batch '普通\普通')
if ((Get-FileHash -LiteralPath (Join-Path $batch "单层\$name.TAR.GZ")).Hash -ne
    (Get-FileHash -LiteralPath $archive).Hash) { throw '普通 ZIP 中的复合文件不应自动递归解压' }

foreach ($hostName in 'classic','modern') {
    $dir = Join-Path $work "混合批量\$hostName"
    [void][IO.Directory]::CreateDirectory($dir)
    Copy-Item -LiteralPath $archive -Destination (Join-Path $dir 'project.tgz')
    Copy-Item -LiteralPath $single -Destination (Join-Path $dir 'plain.gz')
    Copy-Item -LiteralPath $zip -Destination (Join-Path $dir 'nested.zip')
    & $MenuTest "--batch-$hostName" $dll $dir
    if ($LASTEXITCODE) { throw "批量调用失败 $hostName" }
    Get-Process -Name 7zG -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $gui } |
        Wait-Process -Timeout 30
    Assert-ExtractedFile (Join-Path $dir "project\$leaf")
    Assert-ExtractedFile (Join-Path $dir 'plain\plain')
    if ((Get-FileHash -LiteralPath (Join-Path $dir "nested\$name.TAR.GZ")).Hash -ne
        (Get-FileHash -LiteralPath $archive).Hash -or @(Get-ChildItem $dir -Recurse -File -Force).Count -ne 6) {
        throw "混合批量输出错误 $hostName"
    }
}
Write-Output '通过：两套菜单真实混选 TGZ、普通 GZ 和含复合包的 ZIP'

# tar -C ... . 产生 ./ 和 ./目录/，真实文件可能没有显式父目录条目。
$dot = Join-Path $work '点目录.tar.gz'
& tar.exe -czf $dot -C $source .
if ($LASTEXITCODE) { throw '创建点目录样本失败' }
$originalHash = (Get-FileHash -LiteralPath $dot).Hash
$dotOut = Join-Path $work "合并\$name"
Invoke-Extraction $dot $dotOut '-spe'
Assert-ExtractedFile (Join-Path $dotOut $leaf)
if (Test-Path -LiteralPath (Join-Path $dotOut $name)) { throw '同名目录重复嵌套' }
$keep = Join-Path $work "保留\$name"
Invoke-Extraction $dot $keep '-spe-'
Assert-ExtractedFile (Join-Path (Join-Path $keep $name) $leaf)
if ($originalHash -ne (Get-FileHash -LiteralPath $dot).Hash) { throw '点目录原包被改动' }

$links = Join-Path $work '链接'
[void][IO.Directory]::CreateDirectory((Join-Path $links 'project'))
$linkFile = Join-Path $links 'project\a'
Copy-Item -LiteralPath $file -Destination $linkFile
[void](New-Item -ItemType HardLink -Path (Join-Path $links 'project\b') -Target $linkFile)
$linkArc = Join-Path $work '链接.tgz'
& tar.exe -czf $linkArc -C $links './project/a' 'project/b'
if ($LASTEXITCODE) { throw '创建硬链接样本失败' }
$linkOut = Join-Path $work '还原\project'
Invoke-Extraction $linkArc $linkOut '-spe'
Assert-ExtractedFile (Join-Path $linkOut 'a')
Assert-ExtractedFile (Join-Path $linkOut 'b')
[IO.File]::WriteAllText((Join-Path $linkOut 'b'), 'linked')
if ([IO.File]::ReadAllText((Join-Path $linkOut 'a')) -ne 'linked') { throw '硬链接未保留' }

# 压缩后很小，解码后超过扫描缓存。不能截断文件或丢失后出现的根目录。
$big = Join-Path $links 'project\big.bin'
$stream = [IO.File]::Create($big)
try { $stream.SetLength(33MB); $stream.Position = 33MB - 1; $stream.WriteByte(123) }
finally { $stream.Dispose() }
$bigHash = (Get-FileHash -LiteralPath $big).Hash
Copy-Item -LiteralPath $file -Destination (Join-Path $links 'project2')
foreach ($multiple in $false, $true) {
    $items = @('./project/big.bin')
    if ($multiple) { $items += 'project2' }
    $bigArc = Join-Path $work "大文件-$multiple.tar.gz"
    & tar.exe -czf $bigArc -C $links @items
    if ($LASTEXITCODE) { throw '创建超限样本失败' }
    $bigOut = Join-Path $work "超限-$multiple\project"
    Invoke-Extraction $bigArc $bigOut '-spe'
    if ($multiple) {
        Assert-ExtractedFile (Join-Path $bigOut 'project2')
        $bigOut = Join-Path $bigOut 'project'
    }
    if ((Get-FileHash -LiteralPath (Join-Path $bigOut 'big.bin')).Hash -ne $bigHash) { throw '超限回退内容不一致' }
}
Write-Output '通过：点目录去重及保留、硬链接、超限单根与后出现的相似根目录'

$mixed = Join-Path $work "$name.tar.gz"
Copy-Item -LiteralPath $file -Destination (Join-Path $source '其他.bin')
& tar.exe -czf $mixed -C $source $name '其他.bin'
if ($LASTEXITCODE) { throw '创建多目录样本失败' }
$mixedOut = Join-Path $work "多个目录\$name"
Invoke-Extraction $mixed $mixedOut '-spe'
Assert-ExtractedFile (Join-Path (Join-Path $mixedOut $name) $leaf)
Assert-ExtractedFile (Join-Path $mixedOut '其他.bin')
Write-Output '通过：指定路径、同名文件跳过和覆盖、混合批量、普通 GZ、ZIP 及多目录结构'

$empty = Join-Path $work '空包.tgz'
New-GzipFixture $empty ([byte[]]::new(1024))
Invoke-Extraction $empty (Join-Path $work '空包') '-spe'
$bad = Join-Path $work '无效内容.tar.gz'
New-GzipFixture $bad ([IO.File]::ReadAllBytes($file))
Invoke-Extraction $bad (Join-Path $work '无效内容') '-spe' 2
# 在检查同名目录时遇到真正的短读，必须报告损坏，不能当作用户取消或空包。
$raw = Join-Path $work '截断样本.tar'
& tar.exe -cf $raw -C $source $name
if ($LASTEXITCODE) { throw '创建截断样本失败' }
$data = [IO.File]::ReadAllBytes($raw)
$last = $data.Length - 1
while ($last -gt 0 -and !$data[$last]) { $last-- }
$cut = Join-Path $work '截断样本.tar.gz'
New-GzipFixture $cut $data[0..($last - 1)]
$cutOut = Join-Path $work "截断\$name"
Invoke-Extraction $cut $cutOut '-spe' 2
if (Test-Path -LiteralPath (Join-Path $cutOut $leaf)) { throw '扫描失败后不应写出截断的文件' }
$crc = Join-Path $work '校验错误.tar.gz'
$bytes = [IO.File]::ReadAllBytes($archive)
$bytes[-8] = $bytes[-8] -bxor 1
[IO.File]::WriteAllBytes($crc, $bytes)
Invoke-Extraction $crc (Join-Path $work '校验错误') '' 2
foreach ($sample in $dot, $mixed) {
    $bytes = [IO.File]::ReadAllBytes($sample)
    $bytes[-8] = $bytes[-8] -bxor 1
    [IO.File]::WriteAllBytes($crc, $bytes)
    $crcOut = Join-Path $work ("损坏-" + (Split-Path $sample -Leaf) + "\$name")
    Invoke-Extraction $crc $crcOut '-spe' 2
    if ($sample -eq $dot -and @(Get-ChildItem -LiteralPath $crcOut -File -Recurse -ErrorAction SilentlyContinue).Count) {
        throw '同名目录校验失败后不应重放文件'
    }
}
Write-Output '通过：空 TAR、内层格式错误、同名目录扫描时数据截断、外层校验错误'

# Only interact with the child process of the isolated test runtime.
if (!('TarTestDialogs' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class TarTestDialogs {
    delegate bool Visit(IntPtr hwnd, IntPtr p);
    [DllImport("user32.dll")] static extern bool EnumWindows(Visit visit, IntPtr p);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint id);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
    public static bool Click(int pid, int required, int button, bool hiddenPause) {
        bool sent = false;
        EnumWindows(delegate(IntPtr h, IntPtr p) {
            uint id;
            GetWindowThreadProcessId(h, out id);
            if (id != pid || !IsWindowVisible(GetDlgItem(h, required)) ||
                (hiddenPause && IsWindowVisible(GetDlgItem(h, 446)))) return true;
            IntPtr control = GetDlgItem(h, button);
            if (IsWindowVisible(control)) sent = PostMessageW(control, 0xF5, IntPtr.Zero, IntPtr.Zero);
            return !sent;
        }, IntPtr.Zero);
        return sent;
    }
}
'@
}
function Invoke-TestButton([Diagnostics.Process]$Process, [int]$Required, [int]$Button, [bool]$Finished = $false) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while (!$Process.HasExited -and $timer.Elapsed.TotalSeconds -lt 15) {
        if ([TarTestDialogs]::Click($Process.Id, $Required, $Button, $Finished)) { return }
        Start-Sleep -Milliseconds 20
    }
    throw "测试窗口未出现 PID=$($Process.Id) Button=$Button"
}
# Both menu hosts start the actual GUI. A .tgz gives them identical target names.
function Test-MenuExtraction([string]$Sample, [string]$Case, [string]$Base, [string[]]$Files,
    [switch]$Corrupt, [switch]$Existing, [switch]$Overwrite) {
    $sampleHash = (Get-FileHash -LiteralPath $Sample).Hash
    foreach ($hostName in 'classic','modern') {
        $dir = Join-Path $work "交叉\$Case\$hostName"
        [void][IO.Directory]::CreateDirectory($dir)
        $ext = 'tgz'
        $copy = Join-Path $dir "$Base.$ext"
        Copy-Item -LiteralPath $Sample -Destination $copy
        $out = Join-Path $dir $Base
        if ($Overwrite) {
            [void][IO.Directory]::CreateDirectory((Join-Path $out '子目录'))
            [IO.File]::WriteAllText((Join-Path $out $leaf), 'overwrite')
        }
        if ($Existing) {
            [void][IO.Directory]::CreateDirectory($out)
            $sentinel = Join-Path $out 'keep.txt'
            [IO.File]::WriteAllText($sentinel, 'untouched')
        }
        & $MenuTest --dll $dll $copy $Base $hostName | Out-Null
        if ($LASTEXITCODE) { throw "菜单调用失败 $Case $hostName" }
        $children = @(Get-Process -Name 7zG -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $gui })
        if ($Corrupt -and $children.Count -ne 1) { throw 'Expected one error dialog' }
        foreach ($child in $children) {
            [void]$child.Handle
            if ($Overwrite) { Invoke-TestButton $child 441 440 }
            if ($Corrupt) {
                Invoke-TestButton $child 101 2 $true
                Wait-Extraction $child 2
            } else { Wait-Extraction $child }
        }
        if ($sampleHash -ne (Get-FileHash -LiteralPath $copy).Hash) { throw '原包被修改' }
        if ($Existing -and [IO.File]::ReadAllText($sentinel) -ne 'untouched') { throw '误改原文件' }
        $expectedCount = 1 + [int]$Existing.IsPresent
        if (!$Corrupt) {
            foreach ($rel in $Files) {
                $expectedCount++
                $path = Join-Path $out $rel
                if ($rel -like '*big.bin') {
                    if ((Get-FileHash -LiteralPath $path).Hash -ne $bigHash) { throw '大文件错误' }
                } else { Assert-ExtractedFile $path }
            }
            if ($Case -eq '硬链接') {
                [IO.File]::WriteAllText((Join-Path $out 'b'), 'same')
                if ([IO.File]::ReadAllText((Join-Path $out 'a')) -ne 'same') { throw '菜单丢失硬链接' }
            }
        }
        if (@(Get-ChildItem -LiteralPath $dir -File -Recurse -Force).Count -ne $expectedCount) {
            throw "意外残留或文件缺失 $Case $hostName"
        }
    }
}
Test-MenuExtraction $dot '点目录' $name @($leaf)
Test-MenuExtraction $dot '覆盖' $name @($leaf) -Overwrite
Test-MenuExtraction $dot '已有目录' $name @($leaf) -Existing
Test-MenuExtraction $linkArc '硬链接' 'project' @('a','b')
Test-MenuExtraction $mixed '多根' $name @("$name\$leaf",'其他.bin')
Test-MenuExtraction (Join-Path $work '大文件-False.tar.gz') '大文件' 'project' @('big.bin')
Test-MenuExtraction (Join-Path $work '大文件-False.tar.gz') '已有目录大文件' 'project' @('big.bin') -Existing
Test-MenuExtraction $bigArc '已有目录超限多根' 'project' @('project\big.bin','project2') -Existing
Test-MenuExtraction $bigArc '晚出现多根' 'project' @('project\big.bin','project2')
$multiDot = Join-Path $work '连续点.tgz'
& tar.exe -czf $multiDot -C $links '././project/a'
if ($LASTEXITCODE) { throw '创建连续点目录失败' }
Test-MenuExtraction $multiDot '连续点' 'project' @('a')
Test-MenuExtraction $crc '多根校验错误' $name @() -Corrupt
Test-MenuExtraction $crc '已有目录校验错误' $name @() -Corrupt -Existing
Write-Output '通过：两个入口交叉验证点目录、硬链接、大文件、多根、校验失败及原文件保护'

# Check a real overwrite followed by a late CRC failure. The original must return.
$restore = Join-Path $work '恢复'
[void][IO.Directory]::CreateDirectory($restore)
$old = Join-Path $restore '其他.bin'
[IO.File]::WriteAllText($old, 'original')
Invoke-Extraction $crc $restore '-aoa' 2
if ([IO.File]::ReadAllText($old) -ne 'original' -or @(Get-ChildItem -LiteralPath $restore -Force).Count -ne 1) {
    throw '校验失败未恢复覆盖前数据'
}
foreach ($mode in '-aou','-aot') {
    Invoke-Extraction $crc $restore $mode 2
    if ([IO.File]::ReadAllText($old) -ne 'original' -or @(Get-ChildItem -LiteralPath $restore -Force).Count -ne 1) {
        throw "校验失败后未恢复重命名 $mode"
    }
}
$renameDir = Join-Path $work '重命名旧文件'
[void][IO.Directory]::CreateDirectory($renameDir)
Copy-Item -LiteralPath $old -Destination $renameDir
Invoke-Extraction $mixed $renameDir '-aot'
Assert-ExtractedFile (Join-Path $renameDir '其他.bin')
if ([IO.File]::ReadAllText((Join-Path $renameDir '其他_1.bin')) -ne 'original') { throw '旧文件未保留' }
Invoke-Extraction $mixed $restore '-aoa'
Assert-ExtractedFile $old
if (@(Get-ChildItem -LiteralPath $restore -Recurse -Force -Filter '.7z-*').Count) { throw '成功覆盖遗留备份' }
Write-Output '通过：CRC 失败恢复同名原文件，成功覆盖移除备份'

$badLink = Join-Path $work '损坏硬链接.tgz'
$bytes = [IO.File]::ReadAllBytes($linkArc)
$bytes[-8] = $bytes[-8] -bxor 1
[IO.File]::WriteAllBytes($badLink, $bytes)
$protect = Join-Path $work '保护'
[void][IO.Directory]::CreateDirectory((Join-Path $protect 'project'))
$protectedFile = Join-Path $protect 'project\a'
[IO.File]::WriteAllText($protectedFile, 'original')
Invoke-Extraction $badLink $protect '-aoa' 2
if ([IO.File]::ReadAllText($protectedFile) -ne 'original' -or
    @(Get-ChildItem -LiteralPath $protect -Recurse -Force -File).Count -ne 1) {
    throw '损坏包创建硬链接或未恢复原文件'
}
$locked = [IO.File]::Open($protectedFile, 'Open', 'Read', 'None')
try { Invoke-Extraction $linkArc $protect '-aoa' 2 } finally { $locked.Dispose() }
if ([IO.File]::ReadAllText($protectedFile) -ne 'original') { throw '占用文件丢失' }

[IO.File]::SetAttributes($protectedFile, 'ReadOnly')
try {
    Invoke-Extraction $linkArc $protect '-aoa' 2
    if ([IO.File]::ReadAllText($protectedFile) -ne 'original') { throw '只读文件丢失' }
} finally { [IO.File]::SetAttributes($protectedFile, 'Normal') }

# Exercise real pause / resume / cancel dialogs. Use many small files to keep
# the progress window alive without a multi-gigabyte fixture.
$slow = Join-Path $work 'slow.tgz'
$fixture = Join-Path $work '交互样本'
[void][IO.Directory]::CreateDirectory((Join-Path $fixture 'slow'))
$payload = [byte[]](0..255)
for ($i = 0; $i -lt 8000; $i++) {
    [IO.File]::WriteAllBytes((Join-Path $fixture "slow\$i.bin"), $payload)
}
& tar.exe -czf $slow -C $fixture slow
if ($LASTEXITCODE) { throw '创建交互样本失败' }
foreach ($case in 'classic','modern','conflict') {
    $hostName = if ($case -eq 'conflict') { 'modern' } else { $case }
    $dir = Join-Path $work "交互\$case"
    [void][IO.Directory]::CreateDirectory($dir)
    $copy = Join-Path $dir 'slow.tgz'
    Copy-Item -LiteralPath $slow -Destination $copy
    & $MenuTest --dll $dll $copy slow $hostName | Out-Null
    if ($LASTEXITCODE) { throw '交互调用失败' }
    $children = @(Get-Process -Name 7zG -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $gui })
    if ($children.Count -ne 1) { throw '未找到交互测试进程' }
    $child = $children[0]
    [void]$child.Handle
    try {
        Invoke-TestButton $child 446 446
        Start-Sleep -Milliseconds 250
        $beforePause = @(Get-ChildItem $dir -Recurse -File -Force).Count
        Start-Sleep -Milliseconds 250
        if ($beforePause -lt 2 -or $beforePause -ne @(Get-ChildItem $dir -Recurse -File -Force).Count) {
            throw '暂停时仍在写文件'
        }
        if ($case -eq 'conflict') {
            $final = Join-Path $dir slow
            [void][IO.Directory]::CreateDirectory($final)
            $sentinel = Join-Path $final '0.bin'
            [IO.File]::WriteAllText($sentinel, 'external')
            Invoke-TestButton $child 446 446
            Invoke-TestButton $child 101 2 $true
            Wait-Extraction $child 2
            if ([IO.File]::ReadAllText($sentinel) -ne 'external' -or
                @(Get-ChildItem $dir -Recurse -Force).Count -ne 3) { throw '目标冲突时覆盖文件或残留' }
            Write-Output '通过：解压期间新建目标目录时保留外部文件，清除暂存目录'
            continue
        }
        Invoke-TestButton $child 446 446
        $resume = [Diagnostics.Stopwatch]::StartNew()
        do {
            Start-Sleep -Milliseconds 50
            $current = @(Get-ChildItem $dir -Recurse -File -Force).Count
        } while ($current -le $beforePause -and !$child.HasExited -and $resume.Elapsed.TotalSeconds -lt 5)
        if ($current -le $beforePause) { throw '继续后没有进展' }
        Write-Output "通过：$hostName 继续后检测到新增文件 $($resume.ElapsedMilliseconds) ms"
        Invoke-TestButton $child 446 2
        $watch = [Diagnostics.Stopwatch]::StartNew()
        Invoke-TestButton $child 7 6
        Wait-Extraction $child 255
        if (@(Get-ChildItem $dir -Force).Count -ne 1 -or !(Test-Path -LiteralPath $copy)) {
            throw "取消后有残留 $hostName"
        }
        Write-Output "通过：$hostName 暂停、继续、取消和清理 $($watch.ElapsedMilliseconds) ms"
    } finally {
        if (!$child.HasExited) { $child.Kill() }
    }
}
