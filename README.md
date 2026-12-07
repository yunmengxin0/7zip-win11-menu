# 7-Zip Windows 11 右键菜单

基于 Igor Pavlov 的 **7-Zip 26.06** 制作的 Windows 11 x64 社区适配版，完整内置 7-Zip 运行程序、开始菜单入口、Windows 11 一级右键菜单、原生二级传统菜单与 40 种格式“打开方式”，**无需预先安装原版 7-Zip**。

![Windows 11 文件右键菜单中的 7-Zip 入口](docs/Explorer-menu.png)

## 核心特性

- **单文件一键图形化安装/卸载器（`Setup.exe`）**：零运行时依赖的原生 Win32 安装程序（约 2.8 MB），双击即可安装、升级或完全卸载（含滚动进度提示、单实例锁与 Windows 11 系统版本前置校验）。
- **普通账号安全提权**：安装器以当前登录用户权限（`asInvoker`）启动，仅在首次安装需要导入证书时局部提权，应用本体始终准确部署至当前用户；后续同证书升级全程免 UAC。
- **旧版原版 7-Zip 冲突检测**：自动检测 64/32 位注册表及目录残留，安装前可选择“先卸载旧版再安装（推荐，避免双入口）”或“保留旧版并存”。
- **清晰的菜单层级与高 DPI 图标**：
  - **一级右键菜单**：直接展开 **7-Zip**（不含 `CRC SHA`，避免 Win11 三级嵌套无法展开问题），对虚拟对象自动隐藏。
  - **二级传统菜单**：“显示更多选项 → 7-Zip”完整使用原生 `IContextMenu` 实现，保留 **打开压缩包 ▸** 与 **CRC SHA → SHA-256** 等全部校验命令，并升级为高 DPI **32 位预乘 Alpha 全彩透明图标**；通过 `IOleWindow` 抑制系统自动补入的现代副本，消除重复入口。
- **开始菜单与 40 种“打开方式”**：开始菜单可直接搜索并打开 **7-Zip**；自动注册与 7-Zip“系统”页同源的 40 种压缩格式到“打开方式”，且不覆盖已有默认程序。
- **10 年期可导出签名证书 + RFC 3161 时间戳**：支持证书导出备份与换机恢复，MSIX 与 `Setup.exe` 均附加 SHA-256 RFC 3161 时间戳。

## 安装与卸载

直接下载最新版本的单文件安装器 **`7-Zip-Menu-<版本>-win-x64-Setup.exe`** 并双击运行即可；也支持命令行静默操作或 ZIP 脚本安装。完整说明见 [Windows11Menu/INSTALL.md](Windows11Menu/INSTALL.md)。

## 项目结构

```text
7z2606-src/
├── Asm/ C/ CPP/ DOC/              # 7-Zip 26.06 上游源码与许可（仅修改 Explorer 3 个文件）
│   └── CPP/7zip/UI/Explorer/
│       ├── ContextMenu.cpp        # Win11 一级菜单过滤/状态/去重 + 二级菜单高 DPI ARGB 图标
│       ├── ContextMenu.h          # IObjectWithSite 支持
│       └── DllExportsExplorer.cpp # 独立现代/传统 COM CLSID 导出
├── Windows11Menu/                 # Windows 11 MSIX 打包、签名、安装器与测试
│   ├── AppxManifest.xml           # MSIX 清单（开始菜单、40 格式关联、现代/传统 COM）
│   ├── Build.ps1                  # 编译 7-zip.dll + 打包 MSIX + 编译 Setup.exe + 时间戳签名
│   ├── Release.ps1                # 生成单文件 Setup.exe、完整 ZIP 及 SHA-256 校验
│   ├── Manage-SigningCert.ps1     # 10 年期可导出证书创建、仓库外 PFX 备份与导入
│   ├── FileAssociations.ps1       # 从 7z.dll/7zFM.exe 提取 40 种格式资源写入清单
│   ├── Install.ps1                # PowerShell 命令行备用安装脚本
│   ├── INSTALL.md                 # 用户安装、卸载与维护说明
│   ├── Setup/                     # 原生 Win32 C++17 单文件安装/卸载器源码
│   │   ├── Setup.cpp
│   │   ├── Setup.h
│   │   ├── Setup.manifest
│   │   └── Setup.rc
│   └── tests/
│       └── MenuContract.cpp       # 现代/传统菜单层级、去重、虚拟项与 32bpp 图标契约测试
├── docs/                          # 最新验证记录与菜单截图（历史记录归档在 docs/history/）
└── release/                       # 本地生成的发布产物（.gitignore 忽略）
```

查看全部上游 C++ 源码修改：

```bash
git diff upstream-26.06..HEAD -- CPP/
```

## 从源码构建与发布

环境要求：Windows 11 x64、Visual Studio C++ x64 工具链、Windows 10/11 SDK，以及同版本 **7-Zip 26.06 x64** 运行文件（若 `%ProgramFiles%\7-Zip` 不存在，构建脚本会自动复用本机已安装的本项目应用包，或通过 `-Runtime` 指定目录）。

### 1. 管理签名证书（首次发布建议先创建并备份到仓库外）

```powershell
.\Windows11Menu\Manage-SigningCert.ps1 -Status
.\Windows11Menu\Manage-SigningCert.ps1 -Create -BackupPfxPath D:\backup\7-Zip-Menu-Signing.pfx
```

### 2. 编译扩展、MSIX 与单文件 `Setup.exe`

在 **x64 Native Tools Command Prompt for VS** 中运行：

```bat
powershell -NoProfile -ExecutionPolicy Bypass -File Windows11Menu\Build.ps1 -Version 26.6.6.2
```

产物输出在 `Windows11Menu/dist/`（`7-Zip-Menu-x64.msix`、`7-Zip-Menu-x64-Setup.exe`、`7-Zip-Menu.cer`）。

### 3. 生成可分发发布文件

在普通 PowerShell 中运行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File Windows11Menu\Release.ps1
```

`release/` 将生成单文件 **`7-Zip-Menu-<版本>-win-x64-Setup.exe`**、完整 **`7-Zip-Menu-<版本>-win-x64.zip`** 及对应 `.sha256` 校验文件。

### 4. 运行菜单契约回归测试

在 **x64 Native Tools Command Prompt for VS** 中编译并运行 [MenuContract.cpp](Windows11Menu/tests/MenuContract.cpp)：

```bat
cl /nologo /std:c++17 /EHsc /W4 /Fe:Windows11Menu\dist\MenuContract.exe /Fo:Windows11Menu\dist\MenuContract.obj Windows11Menu\tests\MenuContract.cpp ole32.lib shell32.lib user32.lib gdi32.lib uuid.lib
Windows11Menu\dist\MenuContract.exe C:\path\to\example.zip
```

*(在隔离桌面/CI 环境下可加 `--dll CPP\7zip\UI\Explorer\x64\7-zip.dll` 做同进程传统菜单与 32bpp 图标校验。)*

## 验证记录与许可

- 最新本机验证记录：[docs/verification-26.6.6.2.md](docs/verification-26.6.6.2.md)（历史版本见 `docs/history/`）
- 上游 7-Zip 保留原有许可，本项目新增脚本、安装器与菜单修改采用 `LGPL-2.1-or-later`：[License.txt](DOC/License.txt) · [copying.txt](DOC/copying.txt) · [unRarLicense.txt](DOC/unRarLicense.txt)
