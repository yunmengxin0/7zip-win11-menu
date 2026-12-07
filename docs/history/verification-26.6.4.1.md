# 26.6.4.1 本机验证

2026-12-07，Windows 11 22631 x64；旧版 MSI 已卸载。

- 从已安装应用包取得 26.06 运行文件，编译、MSIX 清单校验、打包、签名及升级成功。
- 在资源管理器“显示更多选项”中确认只有一个 7-Zip 入口，另有独立 CRC SHA 分组，算法子菜单可以展开。
- 用已安装的经典 COM 处理程序初始化 ZIP 选区、生成菜单并调用“SHA-256 -> check.zip.sha256”；生成文件与 PowerShell Get-FileHash 的结果一致。
- 普通文件、ZIP、文件夹的现代 IExplorerCommand 菜单均不含 CRC SHA。
- 发布 ZIP 校验值和 git diff --check 通过。

经典处理程序只补充校验分组，因为 Windows 会将现代 7-Zip 命令也显示在经典菜单中；直接注册完整经典处理程序会产生重复的 7-Zip 入口。校验分组仍读取原版 CRC 菜单选项。旧版 MSI 无需重新安装。
