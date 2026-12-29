# 26.6.6.8 候选版菜单比对与验证

2026-12-29 · Windows 11 x64 Build 22631 · MSVC x64 14.44 · WiX 5.0.2 · Windows PowerShell 5.1 和 PowerShell 7.6.9

## 结论

两套菜单都能复现同一个执行错误。先给 `说明 1.2.3.zip` 生成“解压到”命令，再换成 `备份.7z`，旧实现允许把后者解压进 `说明 1.2.3\`。这一点在原版 26.06 和项目 26.6.6.7 的接口测试中都能触发。候选版拒绝这两次过期调用，均返回 `E_INVALIDARG`，没有启动解压程序。

查询时当前账号没有注册此应用。`Setup.exe --status` 返回 `InstalledVersion=none` 和 `ClassicCount=0`。两个打包菜单类的直接激活都得到 `0x80040154`。注册缺失可能导致两个入口都不可见，无法据此判断之前每一次异常的原因。本次没有安装、卸载或重启资源管理器。

## 对照来源

- 原始文件为用户提供的 `7z2606-src.7z`，共 1,554,409 字节，SHA-256 为 `E0364D39E8208557D939472C9A12D02ED1C12F45CA402E3B408BCAA63B36DD93`。解出的 1,292 个文件与原始导入提交 `4e3d2af` 逐一匹配。
- 改动前的提交为 `c9d09ec`（`v26.6.6.7`）。原包内 1,287 个文件相同、5 个有差异、无删除，四个上游目录另增 4 个文件。差异集中在 Explorer 扩展、复合 TAR 和图形解压程序的构建规则。该版重新编译的 DLL 与既有 MSIX 中的 DLL 在 99 组探测记录中一致。
- 改动后的上游目录有 1,285 个文件保持一致，7 个有差异、无删除，另增 7 个文件。相对 26.6.6.7 只改动 Explorer 扩展及 FileManager 的构建清单。`Asm/`、`C/`、`Common/Extract.cpp`、`CompoundTar.h`、`ExtractTar.cpp/h` 和 GUI 构建规则均与 26.6.6.7 相同。
- 此版是未提交工作区快照，内部修订号从 `26.6.6.7` 递增到 `26.6.6.8`，上游版本仍为 26.06。包身份、两个打包 CLSID、文件关联和安装方式未变。候选构建与原有 `dist/` 根目录文件及正式 `release/` 隔离。

## 复现和改动

以下是直接调用 COM 接口所得的行为。测试同时启用级联、图标和全部命令，个别用例再覆盖选项。表中的数字为实际可枚举的一级菜单子命令数。

| 操作 | 26.6.6.7 | 26.6.6.8 |
| --- | --- | --- |
| 首次查询 ZIP 的快速状态，直接枚举，不先取标题 | 返回 `E_NOTIMPL` | 11 项 |
| 先展开 ZIP，切换到 TXT，只走快速状态再枚举 | 仍为 ZIP 的 11 项 | 6 项压缩操作 |
| 同一个 ZIP 只保留“添加到压缩包” | 仍有 11 项 | 1 项 |
| 从 TXT 切换到“此电脑” | 虽已隐藏，仍可枚举 6 项 | 隐藏且枚举为空 |
| 同时选择 ZIP 和虚拟对象 | 丢弃虚拟对象，按单个 ZIP 展示 | 对整个选区隐藏 |
| 前 16 项为压缩包，第 17 项为目录或 TXT | 两个入口仍提供解压和测试 | 两个入口都收起这些命令 |
| 只提供 `CF_HDROP`，选 ZIP 和外观像 ZIP 的目录 | 传统菜单误判为两个文件 | 缺少属性时核对目录 |
| 关闭全部命令，或仅启用不适用于当前对象的命令 | 传统菜单残留空的 7-Zip，平铺时可能留下分隔线 | 不占用命令编号，不插入空项 |
| 仅保留独立 CRC SHA | 额外出现空的 7-Zip | 只留 CRC SHA |
| 传统菜单仅分到 1 或 2 个编号，选中 ZIP | 都只有空的 7-Zip | 1 个编号不插入，2 个编号提供 7-Zip 和“打开压缩包” |
| 文件名含 `&`，或明确关闭菜单图标 | 一级标题带 Win32 转义，图标仍返回 | 转义只用于原生菜单，一级菜单尊重图标设置 |

### 两个入口如何共用原版命令

- [MenuCommands.cpp](../CPP/7zip/UI/Explorer/MenuCommands.cpp) 保存选区、设置、命令、目标目录和执行参数。提取目录沿用分卷规则并调用现有 `GetCompoundTarName`。命名、压缩、解压、测试和校验仍由原版公共函数处理。
- [ContextMenu.cpp](../CPP/7zip/UI/Explorer/ContextMenu.cpp) 负责传统菜单、右键拖放、图标及数字编号、ANSI 和 Unicode 动词。重新初始化时先清除上一份命令。按调用方的编号范围生成非空层级，返回占用的相对编号范围，见 [Microsoft 的 QueryContextMenu 约定](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-icontextmenu-querycontextmenu)。
- [ExplorerCommand.cpp](../CPP/7zip/UI/Explorer/ExplorerCommand.cpp) 按当前选区生成直接操作。每个枚举器有独立位置，子命令共享只读选区。执行前逐项比对路径和顺序，避免把旧目标套给新选区。快速状态需要额外判断时按 [GetState 约定](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-iexplorercommand-getstate) 返回 `E_PENDING`。
- [DllExportsExplorer.cpp](../CPP/7zip/UI/Explorer/DllExportsExplorer.cpp) 区分两个打包类的接口，保留原版 CLSID 对两套接口的支持。三种宿主兼容模式保持不变。自动模式使用 `IOleWindow` 识别传统宿主，这一经验判断还需要在其他 Windows 版本上验证。

默认 ZIP 的一级菜单有 11 项。传统菜单保留 31 个可执行项及 3 个子菜单编号，包含按格式打开和 CRC SHA。资源管理器的 [EnumSubCommands 文档](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-iexplorercommand-enumsubcommands) 说明子命令下不支持再嵌套一层，故只有传统菜单保留这两个子菜单。设置为平铺或关闭部分命令后，位置与数量会变化。

原版对至少 16 项的传统菜单使用带下划线的预览名称。本版保留这种预览，实际命名和可用性判断使用宿主传来的全部路径。一级菜单直接显示完整选区算出的名称。若宿主只交付部分选区，扩展无法提前判断尚未收到的文件。

## 验证结果

### 仓库内可重复运行的测试

在 VS x64 开发环境运行。下面的路径指向此次保留的独立候选构建。自行构建到默认 `dist/` 后可省略 `-Dist`，用 `-OldSetup` 指定另一份旧版安装器。

```powershell
.\Windows11Menu\tests\Run-Tests.ps1 `
    -Dist .\Windows11Menu\dist\candidate-26.6.6.8 `
    -OldSetup .\Windows11Menu\dist\7-Zip-Menu-x64-Setup.exe
```

- PowerShell 5.1 和 7.6.9 各运行一遍完整测试，均通过。测试从候选 MSIX 提取 DLL 和 7-Zip 程序，菜单设置在测试进程中重定向。`-IncludeInstalled` 需要先有已安装的包，此次未启用。
- [MenuSelectionContract.h](../Windows11Menu/tests/MenuSelectionContract.h) 覆盖类接口、1 至 36 个可用编号、Shift、菜单复用、虚拟对象、设置变更、混选、缺少属性和右键拖放。原来的校验命令判定会误伤文件名中的 `SHA` 和 `CRC`，现已用 `SHA & CRC.zip` 做回归。
- [MenuActionsContract.ps1](../Windows11Menu/tests/MenuActionsContract.ps1) 实际执行一级菜单批量 ZIP、解压到、传统菜单 7z、生成 SHA-256 和右键拖放解压。第 17 项与建议包名冲突时生成 `菜单 选择_2.zip`，原包未改动，解开新包逐个核对了 17 个输入的内容。
- [ExtractionContract.ps1](../Windows11Menu/tests/ExtractionContract.ps1) 用系统 `tar.exe` 独立制样。`.tar.gz`、`.tgz`、`.tar.xz`、`.txz`、`.tar.bz2`、`.tbz2`、`.tar.zst`、`.tzst`、`.tar.lzma` 分别经两个菜单解压到独立目录，18 组均核对文件哈希、原包和中间 TAR。另测“解压到当前位置”、中文空格路径、去重、重名、普通 GZ、混合批次、空包、截断及校验错误。
- 安装器版本排序、降级保护、窗口关闭保护、两类菜单注册和拖放目标、旧 EXE 混用、缺文件、包损坏、签名及时间戳、源码不匹配和发布中断恢复测试均通过。重新编译 `7zFM.exe` 也通过，打包仍沿用同版本运行库中的文件管理器。

### 本次额外比对

- 将原版、旧项目、旧包和候选包分别放进隔离目录。用记录参数的替身程序捕获 `7zG.exe`、`7zFM.exe` 收到的命令行和共享内存文件列表。去掉临时映射名后，候选版对旧项目的 254 次正常调用（传统 201 次、一级 53 次）程序、参数和输入全部一致。与原版的 201 次传统调用相比，只有复合 TAR 的“解压文件”和“解压到”两处目录名按预期不同。记录参数的测试没有发送邮件或实际执行全部命令，真实压缩解压另见上面的文件验证。
- 用临时进程托管两个 COM 类，从另一进程对 ZIP、TXT 和目录查询。传统层级、一级菜单 11/6/6 项、重复枚举和模拟传统宿主去重均通过。释放后 `DllCanUnloadNow` 返回 `S_OK`。没有把临时类写入系统注册表。
- 37 组命令设置、两种级联状态、36 种编号范围、五种查询标志和三种对象共 39,960 次传统查询，另有 222 次一级菜单检查。没有出现重复或越界编号、空子菜单或多余的空菜单分隔线。另对 ZIP 连续运行三轮，预热后 GDI 和 USER 对象数量保持稳定。
- 检查了 1,309 个构建输入、101 个运行库文件和 4 个输出记录。EXE 与内部 MSIX 的签名和 RFC 3161 时间戳有效。MSI 按当前构建流程没有独立签名。用 WiX 提取其内嵌 EXE，SHA-256 与单独的已签名安装器一致。建议试用 EXE，内部 MSIX 不单独分发。

这些测试覆盖 DLL 行为、跨进程调用和真实文件输出。未验证本机安装后的资源管理器实际显示、菜单排序、其他 Windows 构建或与另一份 7-Zip 并存时的去重效果。
