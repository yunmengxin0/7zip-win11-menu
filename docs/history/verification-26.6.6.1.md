# 26.6.6.1 本机验证（Bug 专项排查与修复）

日期：2026-12-07。Windows 11 x64，系统内部版本 22631。

## 修复的 8 处问题

1. **右键菜单二次展开为空**（`CPP/7zip/UI/Explorer/ContextMenu.cpp`）：`EnumSubCommands` 返回前重置 `CurrentSubCommand = 0`，修复同一命令实例重复枚举时返回空菜单的问题。
2. **虚拟对象/无命令时显示无效 `7-Zip ▸` 箭头**（`ContextMenu.cpp`）：`LoadItems` 对空路径短路并缓存同选区结果避免重复磁盘查询；`GetState` 对空路径或空子菜单返回 `ECS_HIDDEN`。
3. **`GetSite` / `GetState` / `EnumSubCommands` 空指针保护**（`ContextMenu.cpp`）：补齐 `E_POINTER` 防御。
4. **旧版 7-Zip 无引号带空格卸载路径解析失败**（`Windows11Menu/Setup/Setup.cpp`）：新增 `SplitCommandLinePath`，正确处理类似 `C:\Program Files\7-Zip\Uninstall.exe` 的无引号带空格路径及 `MsiExec /I` / `-I` 转换。
5. **Windows 10 前置系统版本拦截**（`Setup.cpp` / `Install.ps1`）：通过 `RtlGetVersion` 校验 Build >= 22000，在弹 UAC 导证书前提前拦住不兼容系统，避免残留孤立证书。
6. **取消旧版卸载后静默继续安装**（`Setup.cpp`）：调用旧版卸载器后重新运行 `DetectClassicSevenZip()` 复检，若旧版仍在系统中则二次确认。
7. **优雅重启资源管理器 & 已提权免多余派生**（`Setup.cpp`）：重启资源管理器先向 `Shell_TrayWnd` 发送 `0x05B4` 优雅退出并等待，超时才回退终止；进程已提权时直接在进程内操作证书库。
8. **图标模糊**（`Build.ps1`）：直接使用源码多分辨率 `CPP/7zip/UI/FileManager/FM.ico`（16/32/48）作为 `Setup.exe` 图标，并用其 48×48 帧高质量渲染开始菜单 `Logo.png` / `SmallLogo.png`。

## 验证结果

- `Build.ps1 -Version 26.6.6.1` 与 `Release.ps1` 编译零警告通过；MSIX 与 `Setup.exe` 均带 DigiCert RFC 3161 时间戳，`Get-AuthenticodeSignature` 为 `Valid`。
- 零 UAC 原地升级：`26.6.6.0` → `26.6.6.1` 返回 `ExitCode=0`，`Setup.exe --status` 报 `OsVersion=10.0.22631 (Win11+)`、`InstalledVersion=26.6.6.1`。
- 回归测试全项通过（`RegTestExit=0`）：
  - 虚拟对象（此电脑 `::{20D04FE0-3AEA-1069-A2D8-08002B30309D}`）返回 `ECS_HIDDEN`；
  - 同一现代命令实例连续两次 `EnumSubCommands` 均返回 `11` 项且不含 `CRC/SHA`；
  - `IOleWindow` 传统菜单宿主抑制返回 `ECS_HIDDEN`；`GetSite(nullptr)` 返回 `E_POINTER`；
  - 传统菜单层级保持单根 `7-Zip → CRC SHA → SHA-256`；开始菜单 `7-Zip` 可见。
