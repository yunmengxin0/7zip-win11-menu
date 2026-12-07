# 安装 7-Zip Windows 11 右键菜单

适用于 Windows 11 x64。ZIP 中包含运行所需的程序。首次安装时，需要管理员批准将发布者公钥加入本机的“受信任人”证书库。该证书会影响本机对这个发布者所签软件的信任，请先核对来源。

1. 从同一版本的发布页下载 ZIP 和 `.sha256` 文件。在 PowerShell 中运行 `Get-FileHash .\7-Zip-Menu-26.6.5.3-win-x64.zip`，与发布页的校验值核对。其他版本请替换文件名。
2. 将 ZIP 完整解压到一个目录，打开该目录中的 PowerShell，运行以下命令。仅在你信任下载来源时运行脚本。

   ```powershell
   powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Install.ps1
   ```

3. 首次安装时，在 Windows 提示中确认导入证书。脚本会核对 MSIX 的签名者与随包公钥，检查 Windows 验签结果，然后为当前用户安装。签名和公钥也可手动查看。

   ```powershell
   Get-AuthenticodeSignature .\7-Zip-Menu-x64.msix | Format-List Status,SignerCertificate
   Get-FileHash .\7-Zip-Menu.cer -Algorithm SHA256
   ```

4. 在资源管理器里右键一个 ZIP 文件，展开 **7-Zip**。如果原有窗口仍使用缓存的菜单，在任务管理器中重新启动“Windows 资源管理器”后再试。

Windows 11 一级 7-Zip 菜单不显示 CRC SHA。“显示更多选项 → 7-Zip”完整使用原生传统菜单，CRC SHA 位于该 7-Zip 子菜单内，可展开并执行校验命令，无需安装旧版 7-Zip。

## 打开方式

26.6.2.0 会为 7-Zip“系统”页所支持的 40 种格式注册“打开方式”候选项，安装和升级保留已有的默认程序。右键压缩包，选择 **打开方式 → 选择其他应用 → 7-Zip**，再选择“仅一次”；若想把此格式的双击默认程序改为本包，选择“始终”。首次选择时，7-Zip 可能位于“更多选项”中。

如果同时安装了原版 7-Zip，可能还会出现“7-Zip File Manager”，本包名称为“7-Zip”。一级 **7-Zip** 子菜单仍按原版的选区规则与“工具 → 选项 → 7-Zip”的菜单项目设置显示，与默认打开程序的选择独立。

## 卸载

在当前用户的 PowerShell 中运行以下命令。

```powershell
Get-AppxPackage Local.SevenZip.ExplorerMenu | Remove-AppxPackage
```

若也要移除对该发布证书的信任，在解压目录中打开管理员 PowerShell，使用随包 CER 的准确指纹删除该证书。保留同一证书签名的其他本地软件时，应保留其信任。

```powershell
$cert = Get-PfxCertificate -FilePath .\7-Zip-Menu.cer
Remove-Item -LiteralPath "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)"
```

本项目基于 7-Zip 26.06。完整源码、菜单改动和构建脚本随同一版本的仓库标签提供。上游版权和各组件许可见随包的 `License.txt`、`copying.txt` 和 `unRarLicense.txt`。
