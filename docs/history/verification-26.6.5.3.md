# 26.6.5.3 本机验证

日期：2026-12-07。Windows 11 x64，系统内部版本 22631。

## 修正结果

- 现代菜单：7-Zip 保留压缩、解压命令，不显示 CRC SHA。
- 传统菜单：显示更多选项 → 7-Zip → CRC SHA；无独立 CRC SHA 根菜单。
- 传统菜单完整使用上游 `CZipContextMenu::QueryContextMenu` / `InvokeCommand`，撤销 26.6.4.1 的 checksum-only 分支和强制拆分。
- 两处菜单各显示一个 7-Zip 入口，无需安装旧版 MSI。

## 验证

- 清理后编译 x64 扩展、制作 MSIX、签名、安装升级成功。
- 在资源管理器实测 ZIP：现代菜单无 CRC SHA；传统菜单只有一个 7-Zip；其内部含原生打开压缩包子菜单、压缩和解压命令、CRC SHA 子菜单。
- 从传统菜单实际点击 `SHA-256 -> check.zip.sha256`，生成文件内容与 PowerShell `Get-FileHash` 一致：`2458099f6012f8c0d295476eead5ca77458e3b7c43f5c59d5df9827d274e3d58`。
- 直接通过已安装包的原生 IContextMenu 执行普通文件的校验文件生成，结果也与 Get-FileHash 一致。
- `Windows11Menu/tests/MenuContract.cpp` 对 ZIP、普通文件、目录、包含中文和空格的路径验证：根菜单只有 7-Zip；CRC SHA 嵌套于其内部；保留其他命令；现代菜单递归枚举无 CRC/SHA。
- 旧版 `%ProgramFiles%\7-Zip` 未恢复，系统默认打开程序未改动。

测试程序编译（VS x64 开发环境，先创建输出目录）：

```powershell
cl /nologo /EHsc /W4 /Fe:Windows11Menu/dist/MenuContract.exe /Fo:Windows11Menu/dist/MenuContract.obj Windows11Menu/tests/MenuContract.cpp ole32.lib shell32.lib user32.lib uuid.lib
Windows11Menu/dist/MenuContract.exe C:\path\to\example.zip
```

测试要求原生菜单设置启用级联及 CRC SHA；测试只读取现有设置。

## 兼容性范围

为避免现代 verb 在传统菜单中重复，现代根命令通过 IObjectWithSite 查询 IOleWindow：本机传统适配器提供此接口，现代菜单宿主不提供。不依赖 `fOkToBeSlow`、时间或窗口标题。该区别经本机实测，但不是微软承诺的跨版本菜单类型标识，其他 Windows 版本需要复测。

传统菜单通过 MSIX 的 surrogate COM 承载；本机原生位图图标显示较小，菜单层级和命令执行已验证。

构建脚本增加 clean，避免上游 makefile 未跟踪全部头文件依赖导致类布局改变后使用旧目标文件。
