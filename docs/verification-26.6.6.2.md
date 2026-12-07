# 26.6.6.2 本机验证（GUI 与二级菜单专项优化）

日期：2026-12-07。Windows 11 x64，系统内部版本 22631，200% DPI。

## 改进内容

1. **二级菜单高 DPI 全彩透明图标**（`CPP/7zip/UI/Explorer/ContextMenu.cpp`）：
   - 将原版 `13×13 1bpp` 黑白 `MenuLogo.bmp`（`MIIM_CHECKMARKS` / `hbmpUnchecked`）升级为按系统小图标尺寸（`SM_CXSMICON×SM_CYSMICON`）从内嵌多分辨率 `FM.ico`（`L"IDI_ICON"`）渲染的 **32 位预乘 Alpha ARGB DIBSection**，通过现代 `MIIM_BITMAP`（`hbmpItem`）插入；仅在 `hMenu != NULL` 且启用“菜单图标”时创建，失败时回退到 `IDB_MENU_LOGO`。
2. **`Setup.exe` 图形界面升级**（`Windows11Menu/Setup/Setup.cpp`）：
   - 新增原生 Windows 11 滚动进度 `TaskDialog`（`TDF_SHOW_MARQUEE_PROGRESS_BAR` + `TDF_CALLBACK_TIMER` 线程安全步骤文案刷新），消除点击安装/卸载后的 2–4 秒屏幕空白期。
   - 新增用户级单实例互斥体 `Local\SevenZipWin11MenuSetupMutex`，防止重复双击并发部署。
   - 去除无旧版冲突时主弹窗正文末尾多余空行。

## 验证结果

- `Build.ps1 -Version 26.6.6.2` 与 `Release.ps1` 编译零警告通过；MSIX 与 `Setup.exe` 均带 DigiCert RFC 3161 时间戳。
- **二级菜单图标与结构验证**：
  - 200% DPI 下 `GetMenuItemInfoW` 读出 `hbmpItem` 为 `32×32 32bpp` 预乘 ARGB DIBSection（`opaque=800, transparent=224, premulViolations=0`），`hbmpUnchecked` 为空。
  - 单 ZIP、普通文件、文件夹、双文件多选、文件+文件夹多选 5 类场景的传统菜单层级完整（含 `7-Zip → 打开压缩包 ▸`、`7-Zip → CRC SHA → SHA-256`）。
  - 现代菜单实时 COM 返回中文子命令 11 项，无 `CRC/SHA`。
- **`Setup.exe` 实时 GUI 端到端验证（UI Automation）**：
  - 主弹窗文字排版完整无多余尾行，图标 `64×64`（200% DPI 清晰）。
  - 重复启动第二实例弹出“安装程序已在运行”互斥提示。
  - 真实触发主弹窗“升级 / 修复安装到 26.6.6.2”按钮后，成功观测到进度窗（`正在升级 7-Zip Windows 11 右键菜单...`）并平滑切换至完成页（`安装成功！`，含“打开 7-Zip 文件管理器 / 重启 Windows 资源管理器 / 关闭”按钮），点击关闭后 `exitCode=0`，`InstalledVersion=26.6.6.2`。
- **`7zFM.exe` 实时 GUI 验证**：从已安装 MSIX 启动正常，内置 `7-zip.chm` 与 `Lang\zh-cn.txt` 完整。
