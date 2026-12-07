# 26.6.2.0 本机验证

验证日期：2026-12-07。环境：Windows 11 x64，已安装原版 7-Zip 26.06 和 WinRAR。

- `Windows11Menu/Build.ps1` 编译、清单校验、MSIX 打包和签名成功；Windows 验签状态为 `Valid`。
- 本机包 `Local.SevenZip.ExplorerMenu` 为 26.6.2.0，状态为 `Ok`。
- 生成的清单含 40 种格式；逐项检查 `OpenWithProgids`，均有指向本包 AppUserModelID 的注册。
- 通过 `ShellExecuteExW` 指定本包生成的 ProgID，分别打开 ZIP、7Z、RAR。进程路径属于安装包目录，命令行参数与窗口标题均指向对应测试压缩包。ZIP 文件名含中文和空格。
- 资源管理器界面确认 ZIP 一级菜单中有 `7-Zip`；应用选择器中有本包的 `7-Zip` 候选项。原版 `7-Zip File Manager` 也在列表中，两者可以并存。本轮未点击“始终”修改默认程序。
- `.zip`、`.7z`、`.rar` 的 UserChoice 仍为原来的 WinRAR ProgID，`.txt` 的 UserChoice 也与升级前记录相同。
- 发布 MSIX 中的 `7-zip.dll`、`7zFM.exe` 和 `7z.dll` 与本机安装版本的 SHA-256 一致。
- 发布 ZIP 包含 MSIX、公钥证书、安装脚本、更新后的说明和三份许可证；ZIP 与 `.sha256` 校验值一致。
- `git diff --check` 通过。

本轮新增功能的验证范围为文件关联注册及打开动作；未逐一打开全部 40 种格式，也未逐项重测压缩、解压等原版命令。菜单 C++ 实现未在本版本修改。格式列表在构建时取自与原版“系统”页相同的资源，不是跟随“系统”页关联选择动态隐藏菜单。
