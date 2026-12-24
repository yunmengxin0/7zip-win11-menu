# 7-Zip Windows 11 右键菜单

基于 Igor Pavlov 的 **7-Zip 26.06** 制作的 Windows 11 x64 社区适配版，完整内置 7-Zip 运行程序、开始菜单入口、Windows 11 一级右键菜单、原生二级传统菜单与 40 种格式“打开方式”，**无需预先安装原版 7-Zip**。

![Windows 11 文件右键菜单中的 7-Zip 入口](docs/Explorer-menu.png)

## 26.6.6.7 更新 · 一次解开 `.tar.gz`

右键单击 `project.tar.gz`，在 **7-Zip** 中选择 **解压到 `project\`**，就能直接得到里面的文件，无需再解压一次 `.tar`。Windows 11 一级菜单和传统菜单均支持此功能，“解压到当前位置”和“解压文件…”也会自动解开两层。

- 支持 `.tar.gz`、`.tgz`、`.tar.xz`、`.txz`、`.tar.bz2`、`.tbz2`、`.tar.zst`、`.tzst` 和 `.tar.lzma`，可与普通压缩包一起批量解压。
- 解压过程中不会写出中间 `.tar` 文件。开启同名目录去重时，程序会先检查目录结构，只有全部内容都在同名目录下才合并这一层。
- 保留原有的覆盖提示、进度显示、暂停和取消操作。普通 `.gz`、“打开压缩包”和 `7z.exe` 命令行的行为保持不变。

## 核心特性

- **单文件一键图形化安装/卸载器（`Setup.exe`）**：零运行时依赖的原生 Win32 安装程序（约 2.8 MB），双击即可安装、升级或卸载（含滚动进度提示、单实例锁与 Windows 11 系统版本前置校验）。
- **普通账号安全提权**：安装器以当前登录用户权限（`asInvoker`）启动，仅在首次安装需要导入证书时局部提权，应用本体默认部署至启动安装器的用户；后续同证书升级全程免 UAC。
- **旧版原版 7-Zip 冲突检测**：自动检测 64/32 位注册表及目录残留，安装前可选择“新版安装成功后卸载旧版（推荐）”或“保留旧版并存”。
- **清晰的菜单层级与高 DPI 图标**：
  - **一级右键菜单**：直接展开 **7-Zip**（不含 `CRC SHA`，避免 Win11 三级嵌套无法展开问题），对虚拟对象自动隐藏。
  - **二级传统菜单**：“显示更多选项 → 7-Zip”完整使用原生 `IContextMenu` 实现，保留 **打开压缩包 ▸** 与 **CRC SHA → SHA-256** 等全部校验命令，并升级为高 DPI **32 位预乘 Alpha 全彩透明图标**；自动模式通过 `IOleWindow` 抑制传统宿主中的现代副本；该判断已在 Windows 11 Build 22631 验证，其他版本保留“恢复一级菜单 / 仅使用原生传统菜单”兼容选项。
- **开始菜单与 40 种“打开方式”**：开始菜单可直接搜索并打开 **7-Zip**；自动注册与 7-Zip“系统”页同源的 40 种压缩格式到“打开方式”，且不覆盖已有默认程序。
- **10 年期可导出签名证书 + RFC 3161 时间戳**：支持证书导出备份与换机恢复，正式发布强制检查 MSIX 与 `Setup.exe` 的签名及 RFC 3161 时间戳。

## 安装与卸载

在 `release/` 中选择 `7-Zip-Menu-26.06-win-x64-Setup.exe`（推荐，带图形向导）或 `7-Zip-Menu-26.06-win-x64.msi`（Windows Installer）。两种安装包都能单独使用，包含相同的右键菜单功能。后续升级建议沿用同一种安装方式。

独立 `.msix` 的公开分发暂列待办；构建流程仍生成 MSIX，供两个安装器在内部部署菜单。完整说明见 [Windows11Menu/INSTALL.md](Windows11Menu/INSTALL.md)。

## 项目结构

```text
7z2606-src/
├── Asm/ C/ CPP/ DOC/              # 7-Zip 26.06 源码与许可
│   ├── CPP/7zip/UI/Common/        # CompoundTar.h 识别复合后缀，ExtractTar.cpp 流式解包
│   ├── CPP/7zip/UI/GUI/           # 构建支持复合压缩包的 7zG.exe
│   └── CPP/7zip/UI/Explorer/
│       ├── ContextMenu.cpp        # Win11 一级菜单过滤/状态/去重 + 二级菜单高 DPI ARGB 图标
│       ├── ContextMenu.h          # IObjectWithSite 支持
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
│       └── ExtractionContract.ps1 # 用包内程序验证复合压缩包解压、混合选择和异常处理
├── docs/                          # 最新验证记录与菜单截图（历史记录归档在 docs/history/）
└── release/                       # 本地生成的发布产物（.gitignore 忽略）
```

查看全部上游 C++ 源码修改：

```bash
git diff upstream-26.06..HEAD -- CPP/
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

脚本验证安装器版本策略、进度窗口关闭保护、三个菜单兼容模式、32bpp 图标及异常发布包的拒绝逻辑。测试从构建好的 MSIX 提取菜单 DLL 和解压程序，用 Windows 自带的 `tar.exe` 创建样本，覆盖九种复合后缀、中文及空格路径、目录去重、重名处理、混合批量解压和损坏包。

传统和现代菜单使用同一份 DLL，测试进程通过注册表重定向隔离菜单设置。加 `-IncludeInstalled` 可额外检查本机注册包（要求用户启用了级联、CRC 和自动兼容模式）。

### 4. 生成可分发发布文件

```powershell
.\Windows11Menu\Release.ps1
```

发布前会核对签名、时间戳、版本、内嵌 MSIX/CER，以及源码 ZIP、运行库和各产物的哈希。构建后修改源码时，需重新构建才能发布。

如果上次替换中断，发布脚本会先恢复，再验证新产物。只恢复 `dist/` 和 `release/`，运行 `Windows11Menu\Release.ps1 -RecoverOnly`。`-SkipSetup` 成功后会移除旧 EXE 和 MSI。正式发布默认拒绝覆盖同版本，确需重发时使用 `-Replace`。

`release/` 生成单文件 **`7-Zip-Menu-<上游版本>-win-x64-Setup.exe`**、**`7-Zip-Menu-<上游版本>-win-x64.msi`**、对应源码 **`7-Zip-Menu-<上游版本>-src.zip`** 及各自 `.sha256`。下载文件名使用 `C/7zVersion.h` 中的官方版本。更新上游时同步替换运行文件和清单的主次版本；同一上游版本重打时递增内部版本，确认后用 `-Replace` 替换同名发布文件。源码包含 `BUILD-INFO.json`，记录基础提交、是否存在未提交修改、编译输入哈希和二进制哈希；不会把未提交构建冒充为某个已有标签。

## 验证记录与许可

- 历史本机验证记录：[docs/verification-26.6.6.3.md](docs/verification-26.6.6.3.md)（历史版本见 `docs/history/`）
- 上游 7-Zip 保留原有许可，本项目新增脚本、安装器与菜单修改采用 `LGPL-2.1-or-later`：[License.txt](DOC/License.txt) · [copying.txt](DOC/copying.txt) · [unRarLicense.txt](DOC/unRarLicense.txt)
