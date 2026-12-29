# 开发指南

[返回项目首页](../README.md)

以下命令均在仓库根目录执行。

## 项目结构

```text
7zip-win11-menu/
├── Asm/ C/ CPP/ DOC/              # 7-Zip 26.06 源码与许可
│   ├── CPP/7zip/UI/Common/        # CompoundTar.h 识别复合后缀，ExtractTar.cpp 流式解包
│   ├── CPP/7zip/UI/GUI/           # 构建支持复合压缩包的 7zG.exe
│   └── CPP/7zip/UI/Explorer/
│       ├── MenuCommands.cpp/h     # 一级菜单的选区判断、命名、命令构建与执行
│       ├── ExplorerCommand.cpp    # 一级菜单状态、宿主判断和独立枚举
│       ├── ContextMenu.cpp/h      # 7-Zip 26.06 原版传统菜单与右键拖放
│       └── DllExportsExplorer.cpp # 独立现代/传统 COM CLSID 导出
├── Windows11Menu/                 # Windows 11 MSIX 打包、签名、安装器与测试
│   ├── AppxManifest.xml           # MSIX 清单（开始菜单、40 格式关联、现代/传统 COM）
│   ├── Build.ps1                  # 编译 7-zip.dll 和 7zG.exe、打包 MSIX、编译 Setup.exe 并签名
│   ├── Release.ps1                # 生成 MSI、Setup.exe、源码 ZIP 及 SHA-256 校验
│   ├── Manage-SigningCert.ps1     # 10 年期可导出证书创建、仓库外 PFX 备份与导入
│   ├── PackageValidation.ps1      # 签名、内嵌 MSIX/CER 与版本一致性校验
│   ├── SourceProvenance.ps1       # 构建输入哈希与对应源码快照
│   ├── FileAssociations.ps1       # 从 7z.dll/7zFM.exe 提取 40 种格式资源写入清单
│   ├── Install.ps1                # PowerShell 命令行备用安装脚本
│   ├── INSTALL.md                 # 用户安装、卸载与维护说明
│   ├── Setup/                     # 原生 Win32 C++17 单文件安装/卸载器源码
│   │   ├── Setup.cpp
│   │   ├── Setup.h
│   │   ├── Setup.manifest
│   │   └── Setup.rc
│   └── tests/
│       ├── Run-Tests.ps1          # 安装器、菜单和发布回归检查入口
│       ├── SetupContract.cpp      # 降级保护、进程保护与真实进度窗口
│       ├── ReleaseContract.ps1    # 错配、损坏、缺时间戳、过期构建输入
│       ├── MenuContract.cpp       # 同一 DLL 的两套菜单与隔离设置下的图标检查
│       ├── MenuSelectionContract.h # 选区切换、设置、编号范围、空菜单和混选
│       ├── MenuActionsContract.ps1 # 通过两个菜单压缩、解压、生成校验文件和右键拖放
│       ├── ExtractionContract.ps1 # 两套菜单分别解压全部十五种复合后缀，检查混合选择与异常处理
│       └── TarBenchmark.py       # 对比菜单响应、解压耗时及峰值工作集
├── docs/                          # 最新验证记录与菜单截图（历史记录归档在 docs/history/）
└── release/                       # 本地生成的发布产物（.gitignore 忽略）
```

在 Git 工作区可从 26.06 原始导入提交查看已跟踪的 C++ 变更，再列出尚未跟踪的新文件。

```bash
git diff 4e3d2af -- CPP/
git ls-files --others --exclude-standard -- CPP/
```

## 从源码构建与发布

环境要求：Windows 11 x64、Visual Studio C++ x64 工具链、Windows 10/11 SDK，WiX Toolset 5 CLI，以及同版本 **7-Zip 26.06 x64** 运行文件（若 `%ProgramFiles%\7-Zip` 不存在，构建脚本会自动复用本机已安装的本项目应用包，或通过 `-Runtime` 指定目录）。

### 1. 管理签名证书（首次发布建议先创建并备份到仓库外）

```powershell
.\Windows11Menu\Manage-SigningCert.ps1 -Status
.\Windows11Menu\Manage-SigningCert.ps1 -Create -BackupPfxPath D:\backup\7-Zip-Menu-Signing.pfx
```

### 2. 编译扩展并打包 MSI 与 `Setup.exe`

在 **x64 Native Tools Command Prompt for VS** 中运行：

```bat
dotnet tool install --global wix --version 5.0.2
powershell -NoProfile -ExecutionPolicy Bypass -File Windows11Menu\Build.ps1 -RequireTimestamp
```

每次构建都在独立的临时源码快照中编译，避免并行构建共用中间文件。产物输出到 `Windows11Menu/dist/`：MSI、EXE、内部 MSIX、证书和 `BuildInfo.json`。WiX 不在 `PATH` 时，用 `-WixPath` 指定 `wix.exe`。记录包含源码、运行库和产物的 SHA-256。

### 3. 运行回归检查

在同一 VS x64 开发环境中运行：

```powershell
.\Windows11Menu\tests\Run-Tests.ps1
# 可指定上一版安装器，额外检查旧 EXE / 新 MSIX 混配会被阻止：
.\Windows11Menu\tests\Run-Tests.ps1 -OldSetup C:\releases\previous-Setup.exe
```

脚本验证安装器版本策略、进度窗口关闭保护、三个菜单兼容模式、原版传统菜单与图标及异常发布包的拒绝逻辑。测试从构建好的 MSIX 提取菜单 DLL 和解压程序，用 Windows 自带的 `tar.exe` 创建样本，覆盖十五种复合后缀、中文及空格路径、目录去重、重名处理、混合批量解压和损坏包。

用 `-Dist <目录>` 可指定独立的构建目录，其中须包含对应的 `BuildInfo.json`、内部 MSIX、证书和安装器。测试会打印实际选用的版本。两套菜单共用包内的 DLL，通过注册表重定向隔离菜单设置。加 `-IncludeInstalled` 可额外检查本机注册包（要求用户启用了级联、CRC 和自动兼容模式）。

### 4. 生成可分发发布文件

```powershell
.\Windows11Menu\Release.ps1
```

正式发布要求从干净 Git 提交构建，当前 HEAD 必须与构建记录一致。源码包仅收录跟踪文件和构建记录。开发快照仍可独立构建。发布前会核对签名、时间戳、版本、内嵌 MSIX/CER，以及源码 ZIP、运行库和各产物的哈希。构建后修改源码时，需重新构建才能发布。

如果上次替换中断，发布脚本会先恢复，再验证新产物。只恢复 `dist/` 和 `release/`，运行 `Windows11Menu\Release.ps1 -RecoverOnly`。`-SkipSetup` 成功后会移除旧 EXE 和 MSI。正式发布默认拒绝覆盖同版本，确需重发时使用 `-Replace`。

`release/` 生成单文件 **`7-Zip-Menu-<上游版本>-win-x64-Setup.exe`**、**`7-Zip-Menu-<上游版本>-win-x64.msi`**、对应源码 **`7-Zip-Menu-<上游版本>-src.zip`** 及各自 `.sha256`。下载文件名使用 `C/7zVersion.h` 中的官方版本。更新上游时同步替换运行文件和清单的主次版本；同一上游版本重打时递增内部版本，确认后用 `-Replace` 替换同名发布文件。源码包含 `BUILD-INFO.json`，记录基础提交、是否存在未提交修改、编译输入哈希和二进制哈希；不会把未提交构建冒充为某个已有标签。

## 验证记录与许可

- [26.6.6.15 双菜单验证与性能回归](verification-26.6.6.15.md)

- [26.6.6.11 传统菜单原版一致性验证](verification-26.6.6.11.md)
- [26.6.6.10 历史候选版复查与验证](verification-26.6.6.10.md)
- [26.6.6.8 候选版菜单比对与验证](verification-26.6.6.8.md)
- 历史本机验证记录：[docs/verification-26.6.6.3.md](verification-26.6.6.3.md)（历史版本见 `docs/history/`）
- 上游 7-Zip 保留原有许可，本项目新增脚本、安装器与菜单修改采用 `LGPL-2.1-or-later`：[License.txt](../DOC/License.txt) · [copying.txt](../DOC/copying.txt) · [unRarLicense.txt](../DOC/unRarLicense.txt)
