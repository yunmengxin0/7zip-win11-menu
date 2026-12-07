# 7-Zip Windows 11 右键菜单

在资源管理器里右键文件或文件夹，直接展开 **7-Zip**，即可打开压缩包、解压到当前位置或同名文件夹，也可以把选中的多个文件添加到一个压缩包。菜单项来自 7-Zip 26.06 的命令列表，会随选区和 7-Zip 菜单设置变化。

26.6.5.3 恢复“显示更多选项 → 7-Zip → CRC SHA”的原生层级。传统菜单完整使用 7-Zip 的 `IContextMenu`，包含打开、压缩、解压和校验命令；Windows 11 一级菜单不显示 CRC SHA。两处菜单均无需另装原版 7-Zip。

![Windows 11 文件右键菜单中的 7-Zip 入口](docs/Explorer-menu.png)

这是基于 Igor Pavlov 的 7-Zip 26.06 制作的社区修改版，当前发布包适用于 **Windows 11 x64**。首次安装需要管理员确认以信任本项目的自签名公钥证书。

## 安装

从对应版本的 Release 下载名称以 `win-x64.zip` 结尾的安装包和同名 `.sha256` 校验文件。解压 ZIP 后，打开其中的 `INSTALL.md`，按步骤执行 `Install.ps1`。包中包含运行所需的 7-Zip 程序、语言文件和公钥证书。[安装、验签与卸载](Windows11Menu/INSTALL.md)

## 打开方式与菜单设置

从 26.6.2.0 开始，安装包会把 7-Zip 注册到 Windows 的“打开方式”。支持的 40 种格式来自原版“工具 → 选项 → 系统”使用的格式资源，构建时自动生成，包含 ZIP、7Z、RAR 等。安装和升级保留现有默认打开程序。

右键压缩包，选择“打开方式 → 选择其他应用 → 7-Zip”。“仅一次”只打开当前文件；需要以后双击也用它时，由你选择“始终”。如果同时安装了原版，列表可能还会出现“7-Zip File Manager”，本包的名称是“7-Zip”。Windows 可能先把新应用列在“更多选项”中。

一级 **7-Zip** 子菜单继续使用原版的命令和显示规则，读取“工具 → 选项 → 7-Zip”中的菜单项目设置。这里的格式联动指使用同一份支持格式列表，并非让“系统”页的关联选择筛掉右键菜单。Windows 已保存的默认应用选择，应通过系统的“打开方式”修改。

## 从源码构建

构建机需要 Windows x64、Visual Studio C++ x64 工具链和 Windows SDK，并准备 **7-Zip 26.06 x64** 运行文件。脚本从本仓库编译菜单扩展，从同版本的 7-Zip 安装目录取得压缩程序、语言文件、帮助和自解压模块。打开 x64 Native Tools Command Prompt，在仓库根目录运行以下命令。

```bat
powershell -NoProfile -File Windows11Menu\Build.ps1
```

默认运行文件目录为 `%ProgramFiles%\7-Zip`；该目录不存在时，自动从已安装的本项目应用包获取同版本运行文件。自定义安装位置可传入 `-Runtime "D:\Apps\7-Zip"`。新版本可传入四段式参数，例如 `-Version 26.6.2.0`。

构建脚本在当前用户的个人证书库中创建或复用项目代码签名证书。私钥设为不可导出。签名后的 MSIX 和公钥 CER 位于 `Windows11Menu/dist/`。在其他电脑上自行构建时，首次安装须信任该次构建使用的证书。

## 制作发布附件

在构建机上信任并验证自己的包后，从仓库根目录运行以下命令。

```bat
powershell -NoProfile -File Windows11Menu\Release.ps1
```

`release/` 会生成包含安装包、公钥证书、安装脚本、安装说明和许可证的 ZIP，以及它的 SHA-256 校验文件。发布时上传这两个附件，并将相同版本的完整源码标签一并公开。安装包的版本取自 MSIX 清单。

## 源码和许可

标签 `upstream-26.06` 对应原始源码包的内容，`v26.6.1.0` 对应首个菜单版本，`v26.6.2.0` 增加“打开方式”注册。运行 `git diff upstream-26.06..v26.6.2.0 -- CPP` 可查看对上游 C++ 代码的全部修改。Windows 11 应用包清单和构建、安装、发布脚本位于 `Windows11Menu/`。[26.6.2.0 本机验证记录](docs/verification-26.6.2.0.md)

上游保留各文件的原有许可，包括 LGPL、BSD、公共领域声明和部分 RAR 代码的附加条款。本项目新增脚本及菜单修改采用 LGPL-2.1-or-later。[上游授权说明](DOC/License.txt) · [LGPL 正文](DOC/copying.txt) · [unRAR 条款](DOC/unRarLicense.txt)
