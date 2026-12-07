# 安装 7-Zip Windows 11 右键菜单

适用于 Windows 11 x64。安装包内置完整的 7-Zip 26.06 运行程序、开始菜单入口、Windows 11 一级右键菜单与原生传统右键菜单，**无需先装原版 7-Zip**。

## 推荐方式：单文件一键安装（无需解压或命令行）

1. 直接运行 **`7-Zip-Menu-26.6.6.1-win-x64-Setup.exe`**。
   - 首次下载运行时，若 Windows SmartScreen 弹出“Windows 已保护你的电脑”，点击 **更多信息 → 仍要运行**（因使用项目自签名证书，尚未购买商业公信证书）。
2. 在安装向导中点击 **一键安装 7-Zip**：
   - **冲突检测**：若本机已安装原版 7-Zip，向导会主动提示，可选择“先卸载旧版再安装（推荐，避免双入口）”或“保留旧版并存”。
   - **普通账号安全提权**：安装程序以当前登录用户权限启动，仅在首次安装需要信任签名证书时弹出一次管理员 UAC 确认，实际应用仍准确安装到当前登录用户。后续升级沿用同一证书时免 UAC。
3. 安装完成后，可直接使用：
   - **开始菜单**：直接搜索并打开 **7-Zip**。
   - **一级右键菜单**：右键文件或文件夹即可展开 **7-Zip**（不含 CRC SHA）。
   - **二级传统菜单**：“显示更多选项 → 7-Zip”完整使用原生传统菜单，**CRC SHA** 位于该 7-Zip 子菜单内。
   - 如果原有文件夹窗口仍缓存旧菜单，可在安装完成页面直接点击 **重启 Windows 资源管理器** 立即刷新。

## 打开方式

安装包为与 7-Zip“系统”页同源的 40 种压缩格式注册了“打开方式”候选项，安装和升级不会覆盖你原有的默认程序。右键压缩包选择 **打开方式 → 选择其他应用 → 7-Zip**，选“仅一次”或“始终”即可。

## 卸载

以下两种方式均可：
- **图形化完全卸载（推荐）**：再次双击 `Setup.exe` → 点击 **卸载 7-Zip Windows 11 右键菜单**，可选择**同时移除本机信任的签名证书**或仅卸载程序。
- **系统设置卸载**：在 Windows **设置 → 应用 → 已安装的应用** 中卸载 **7-Zip Windows 11 Menu**。

---

## 高级用法：命令行 / ZIP 脚本安装

`Setup.exe` 也支持命令行参数：

```powershell
.\7-Zip-Menu-26.6.6.1-win-x64-Setup.exe --status
.\7-Zip-Menu-26.6.6.1-win-x64-Setup.exe --install --quiet
.\7-Zip-Menu-26.6.6.1-win-x64-Setup.exe --uninstall --remove-cert --quiet
```

如果你下载的是完整 ZIP 包并希望手动核验并运行脚本，可在解压目录中运行：

```powershell
Get-FileHash .\7-Zip-Menu-26.6.6.1-win-x64.zip
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Install.ps1
```

## 维护者：签名证书备份与复用

本地构建默认使用可导出、10 年有效期、RSA-3072 的自签名代码签名证书，并自动附加 RFC 3161 时间戳（证书到期后已签名包仍可验证通过）。请使用 `Windows11Menu\Manage-SigningCert.ps1` 将私钥备份到仓库外部路径，以便重装系统或换机后继续用同一签名升级：

```powershell
# 查看当前签名证书状态
.\Windows11Menu\Manage-SigningCert.ps1 -Status

# 创建新的 10 年期可导出发布证书并备份到仓库外（示例）
.\Windows11Menu\Manage-SigningCert.ps1 -Create -BackupPfxPath D:\backup\7z-menu-signing.pfx

# 换机后恢复证书
.\Windows11Menu\Manage-SigningCert.ps1 -ImportPfx -PfxPath D:\backup\7z-menu-signing.pfx
```

本项目基于 7-Zip 26.06。完整源码、菜单改动和构建脚本随同一版本的仓库标签提供。上游版权和各组件许可见随包的 `License.txt`、`copying.txt` 和 `unRarLicense.txt`。
