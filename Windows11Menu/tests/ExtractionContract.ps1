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
    $out = Join-Path $dir $name
    $action = switch ($ext) {
        'tar.gz' { 'modern' }
        'tgz' { 'classic' }
        'tar.xz' { 'here' }
    }
    if ($action) {
        if ($action -eq 'here') { $out = $dir }
        & $MenuTest --dll $dll $arc $name $action
        if ($LASTEXITCODE) { throw "菜单调用失败 $ext" }
        # 菜单等到子进程读完文件列表便返回。只等待本次隔离目录内的解压程序。
        Get-Process -Name 7zG -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $gui } |
            Wait-Process -Timeout 30
    } else {
        Invoke-Extraction $arc $out '-spe'
    }
    Assert-ExtractedFile (Join-Path $out $leaf)
    if ($before -ne (Get-FileHash -LiteralPath $arc).Hash -or
        @(Get-ChildItem -LiteralPath $dir -Recurse -Filter '*.tar').Count) {
        throw "压缩包被更改或存在中间 TAR 文件 $ext"
    }
}
Write-Output '通过：两套菜单实际解压、九种复合后缀、中文路径和同名目录去重'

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
Write-Output '通过：空 TAR、内层格式错误、同名目录扫描时数据截断、外层校验错误'
