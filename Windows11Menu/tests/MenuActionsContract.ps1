param(
    [Parameter(Mandatory)][string]$Runtime,
    [Parameter(Mandatory)][string]$MenuTest,
    [Parameter(Mandatory)][string]$Plain,
    [Parameter(Mandatory)][string]$Zip
)
$ErrorActionPreference = 'Stop'
$work = Join-Path $Runtime ('menu-' + [guid]::NewGuid())
$matrix = Join-Path $work '菜单 选择'
$dll = Join-Path $Runtime '7-zip.dll'
$gui = Join-Path $Runtime '7zG.exe'
$console = Join-Path $Runtime '7z.exe'
[void][IO.Directory]::CreateDirectory((Join-Path $matrix '目录.zip'))
Copy-Item -LiteralPath $Plain -Destination (Join-Path $matrix '普通 文件.txt')
Copy-Item -LiteralPath $Zip -Destination (Join-Path $matrix 'SHA & CRC.zip')
foreach ($n in 0..16) {
    Copy-Item -LiteralPath $Zip -Destination (Join-Path $matrix "batch$n.zip")
}
Copy-Item -LiteralPath $Zip -Destination (Join-Path $matrix '菜单 选择.zip')
& $MenuTest --matrix $dll $matrix
if ($LASTEXITCODE) { throw 'Menu selection contract failed.' }
& $MenuTest --operations $dll $matrix
if ($LASTEXITCODE) { throw 'Menu invocation contract failed.' }

# Wait only for children of this test runtime. A successful Invoke means the list
# was read, not that 7zG has finished writing its output.
Get-Process -Name 7zG -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -eq $gui } | Wait-Process -Timeout 30

function Assert-FileContent([string]$Path, [string]$Hash) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf) -or (Get-FileHash -LiteralPath $Path).Hash -ne $Hash) {
        throw "菜单操作生成的文件缺失或内容不符 $Path"
    }
}

function Expand-Sample([string]$Name, [string]$Destination) {
    & $console x -y "-o$Destination" -- (Join-Path $matrix $Name) | Out-Null
    if ($LASTEXITCODE) { throw "无法验证菜单创建的压缩包 $Name" }
}

$plainHash = (Get-FileHash -LiteralPath $Plain).Hash
$zipHash = (Get-FileHash -LiteralPath $Zip).Hash
Assert-FileContent (Join-Path $matrix 'SHA & CRC\普通 文件.txt') $plainHash
Assert-FileContent (Join-Path $matrix '目录.zip\普通 文件.txt') $plainHash
Assert-FileContent (Join-Path $matrix 'SHA & CRC.zip') $zipHash
$checksum = Get-Content -LiteralPath (Join-Path $matrix '普通 文件.txt.sha256') -Raw -Encoding UTF8
if ($checksum -notmatch "^$plainHash\s") { throw '传统菜单生成的 SHA-256 与原文件不符。' }

$single = Join-Path $work '单个文件'
$batch = Join-Path $work '批量文件'
Expand-Sample '普通 文件.7z' $single
Assert-FileContent (Join-Path $single '普通 文件.txt') $plainHash
Assert-FileContent (Join-Path $matrix '菜单 选择.zip') $zipHash
Expand-Sample '菜单 选择_2.zip' $batch
if (@(Get-ChildItem -LiteralPath $batch -Recurse -File).Count -ne 17) { throw '批量压缩的文件数量错误。' }
Assert-FileContent (Join-Path $batch '菜单 选择.zip') $zipHash
foreach ($n in 0..15) {
    Assert-FileContent (Join-Path $batch "batch$n.zip") $zipHash
}
Write-Output '通过：一级菜单批量 ZIP 和解压到、传统菜单 7z 和 SHA-256、右键拖放解压及内容核对'
