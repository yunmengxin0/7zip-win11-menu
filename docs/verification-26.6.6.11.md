# 26.6.6.11 传统菜单与 7-Zip 26.06 原版一致性验证

2026-12-29，Windows 11 x64 Build 22631。此候选包来自未提交工作区，先前版本的传统菜单改动记录仅供历史比对。

## 传统菜单边界

“显示更多选项”中的 7-Zip 使用用户提供的 7z2606-src.7z 内的原版 ContextMenu.cpp 和 ContextMenu.h。两个文件逐字节一致，保留原有行尾空格。7zFM 的构建清单也恢复为原版。打包入口在 [DllExportsExplorer.cpp](../CPP/7zip/UI/Explorer/DllExportsExplorer.cpp) 中隔离两个 COM 类，传统入口直接转交原版对象处理初始化、菜单构建、命令查询和执行。Windows 11 的独立入口仍由 ExplorerCommand.cpp 和 MenuCommands.cpp 实现。

| 原版文件 | SHA-256 |
| --- | --- |
| ContextMenu.cpp | 004070A218EB4C9BA4B9A55CF4D52C562887E83C7956E07E8376EE083F080D83 |
| ContextMenu.h | 57929076D723185B8C8F0A2F5A7EA38D7AB1D5BFBF47097E1F993CBF7AA5E418 |

[Run-Tests.ps1](../Windows11Menu/tests/Run-Tests.ps1) 固定了这两个文件的原版哈希。[菜单测试](../Windows11Menu/tests/MenuSelectionContract.h) 将原版 CLSID 与打包后的传统入口逐项比较，包括菜单文字、层级、顺序、分隔线、位图位置、状态、相对编号和命令动词。

## 实测结果

- 从新 MSIX 提取 DLL，与单独编译的原版 DLL 在相同语言和菜单设置下比较。81 组传统菜单场景共 1,927 行记录完全一致。包括普通文件、目录、分卷包、复合 TAR、混选、Shift、拖放、级联、图标开关、按格式打开、CRC SHA 和有限编号范围。
- 使用隔离替身记录实际程序名、参数和输入路径。201 次常规传统调用与原版完全一致，另一次异常复用也重现原版行为。一级菜单与 26.6.6.10 的 632 行查询记录和 53 次正常调用一致。未发送邮件。
- Windows PowerShell 5.1 和 PowerShell 7.6.9 均通过完整测试。实际验证批量 ZIP、7z、SHA-256、右键拖放、九种复合 TAR 经两个菜单共 18 组解压、安装器降级与无效发布包拒绝。跨进程 COM 核对 ZIP、文本和目录也通过。
- 仍由 7zG.exe 一步解开复合 TAR。以 project.tar.gz 为例，传统菜单使用 project.tar 目录，一级菜单使用 project 目录。确认解压目标与显示文字相符，未留下中间 TAR 文件。若压缩包内另有 project 根目录，传统目标 project.tar 与它不同名，原有根目录会保留。
- EXE 和内部 MSIX 签名及 RFC 3161 时间戳已验证。MSI 没有单独签名，内嵌 EXE 与独立 EXE 的 SHA-256 一致。

## 原版行为及验证限制

传统菜单使用原版位图、前 16 项预览和有限编号规则。当第 17 项是目录或 TXT，传统菜单可能仍显示解压命令。关闭全部操作时原版可能留下空入口。测试还重现了先初始化新选区、跳过菜单查询、直接调用旧动词时使用旧目标的现象。这些均保留原版行为。一级菜单继续独立检查完整选区及执行前的路径顺序。

当前账号未安装候选包。没有修改系统菜单注册或重启资源管理器。实际视觉、宿主排序及与另一份 7-Zip 共存的去重效果尚未在已安装环境下确认。

## 复测

在 VS x64 开发环境运行。自行从源码包构建时可省略 Dist，OldSetup 指向另一份旧安装器。

```powershell
.\Windows11Menu\tests\Run-Tests.ps1 -Dist .\Windows11Menu\dist\candidate-26.6.6.11 -OldSetup .\Windows11Menu\dist\7-Zip-Menu-x64-Setup.exe
```
