# Repository Guidelines

## 项目结构

- `Asm/`、`C/`、`CPP/` 保留上游 7-Zip 源码。资源管理器扩展位于 `CPP/7zip/UI/Explorer/`。
- `Windows11Menu/` 存放打包、签名和安装脚本。`Setup/` 是 C++17 安装器和 WiX 定义，`tests/` 是回归测试。
- `Windows11Menu/AppxManifest.xml` 定义包身份、菜单注册和文件关联；`docs/` 存放验证记录和截图，`DOC/` 保留上游文档与许可证。

## 构建、测试与发布

在 Windows 11 x64 的 Visual Studio x64 开发环境中运行。需要 Windows SDK、WiX 5，以及与 `C/7zVersion.h` 对应的 x64 运行库，可通过 `-Runtime` 指定路径。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File Windows11Menu/Build.ps1 -RequireTimestamp
./Windows11Menu/tests/Run-Tests.ps1
./Windows11Menu/Release.ps1
```

构建产物在 `Windows11Menu/dist/`，正式 MSI、EXE、源码 ZIP 和校验文件在 `release/`。两处均由 Git 忽略。内部 MSIX 和签名证书由安装器使用；独立 MSIX 暂不公开分发。私钥和 PFX 备份应留在仓库外。

## 代码风格与测试

沿用周围代码的命名、大括号及换行：上游 Explorer C++ 缩进两空格，安装器 C++ 和 PowerShell 缩进四空格。PowerShell 脚本用 PascalCase，函数名用 Verb-Noun。仓库未配置统一的格式化工具。

修改安装器、菜单或发布逻辑时，更新对应的 `*Contract` 测试。覆盖新旧菜单、中文及空格路径、降级保护和无效发布包。`-OldSetup <路径>` 可验证新旧产物混用的拒绝路径；`-IncludeInstalled` 可检查系统中已注册的包。

## Git 协作

提交标题沿用 `feat:`、`fix:`、`chore:`，按实际改动描述。PR 请写明用户可见变化、相关问题、测试结果和 Windows 版本；菜单或安装界面有变化时附截图。发布包应从干净提交构建，并保留哈希供核验。
