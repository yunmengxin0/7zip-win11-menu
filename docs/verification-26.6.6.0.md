# 26.6.6.0 本机验证

日期：2026-12-07。Windows 11 x64，系统内部版本 22631。

## 改动内容

1. **开始菜单入口恢复**：移除 `Windows11Menu/AppxManifest.xml` 中的 `AppListEntry="none"`，未安装原版 7-Zip 的机器也可在开始菜单与系统搜索直接启动 `7-Zip`。
2. **原生单文件图形化安装/卸载器 (`Setup.exe`)**：新增 `Windows11Menu/Setup/`（Win32 C++17 `/MT` 零运行时依赖），内嵌 MSIX 与公钥证书：
   - 以 `asInvoker`（普通用户权限）启动，仅在首次安装未信任证书时通过局部提权 helper 导入 `LocalMachine\TrustedPeople`，随后在当前登录用户上下文通过 WinRT `IPackageManager` 安装，避免普通账号提权装错用户。
   - 内置原版 7-Zip（64/32 位 Uninstall 注册表及目录残留）冲突检测，安装前提供“先卸载旧版再安装”与“保留旧版并存”引导选项。
   - 支持图形化一键升级与卸载（可选同步清理本机签名证书），并提供 `--status`、`--install`、`--uninstall`、`--remove-cert`、`--quiet` 命令行模式。
3. **签名证书规范化与时间戳**：
   - 新增 `Windows11Menu/Manage-SigningCert.ps1`，支持创建 10 年期、RSA-3072、可导出私钥的代码签名证书及仓库外 PFX 加密备份/恢复。
   - `Build.ps1` 支持 `-PfxPath` / `-CertThumbprint` / `-Publisher` 与 RFC 3161 时间戳（默认 DigiCert，备选 Sectigo），同步为 `.msix` 和 `Setup.exe` 签名并加时间戳。
   - `Release.ps1` 直接产出可单独发送的 `7-Zip-Menu-26.6.6.0-win-x64-Setup.exe`（约 2.83 MB）及完整 ZIP 包和 `.sha256` 校验文件。

## 验证结果

- 新建 10 年期可导出发布证书 `D2CF675CDA915E84A7D95AB7849399E4262DB9BB`（有效期至 2036-12-07），并导出 PFX 备份至仓库外目录。
- `Build.ps1 -Version 26.6.6.0` 与 `Release.ps1` 构建通过；MSIX 与 `Setup.exe` 均通过 DigiCert RFC 3161 时间戳签名，信任证书后 `Get-AuthenticodeSignature` 均为 `Valid`。
- 普通权限下运行 `7-Zip-Menu-26.6.6.0-win-x64-Setup.exe --install --quiet`：
  - 首次切换新证书触发一次 UAC 局部导入，随后原地将 `26.6.5.3` 平滑升级为 `26.6.6.0`。
  - 证书信任后再次运行 `--install --quiet`，全程零 UAC 返回 `ExitCode=0`。
- 开始菜单验证：`Get-StartApps` 查到 `7-Zip` (`Local.SevenZip.ExplorerMenu_fjmqazfngb95g!Menu`)。
- 冲突检测验证：临时写入模拟 HKCU `Uninstall\7-Zip` 键，`Setup.exe --status` 准确报出 `ClassicCount=1`（`7-Zip 24.09 (x64)|C:\Program Files\7-Zip`），清理后恢复 `ClassicCount=0`。
- 格式与菜单回归：已安装包注册 40 种格式关联；ZIP、普通文件、目录三类目标均通过传统菜单 `7-Zip → CRC SHA → SHA-256` 与现代菜单无 `CRC/SHA` 验证。
