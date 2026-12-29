<h1 align="center">7-Zip Windows 11 右键菜单</h1>

<p align="center">在 Windows 11 右键菜单里直接压缩、解压，在「显示更多选项」里使用原版 7-Zip。</p>

<p align="center">
  <strong><a href="https://github.com/yunmengxin0/7zip-win11-menu/releases/download/v26.6.6.15/7-Zip-Menu-26.06-win-x64-Setup.exe">下载 EXE 安装包</a></strong>　·　<a href="https://github.com/yunmengxin0/7zip-win11-menu/releases/download/v26.6.6.15/7-Zip-Menu-26.06-win-x64.msi">下载 MSI</a>　·　<a href="https://github.com/yunmengxin0/7zip-win11-menu/releases/tag/v26.6.6.15">源码与 SHA-256 校验</a>
</p>

<p align="center">
  <sub>Windows 11 x64　·　基于 7-Zip 26.06 的社区适配版　·　v26.6.6.15</sub>
</p>

![Windows 11 一级菜单提供常用压缩与解压操作，传统菜单保留按格式打开和 CRC SHA](docs/menu-preview.png)

<details>
<summary>查看完整右键菜单截图（实机版本 26.6.6.13）</summary>

| Windows 11 一级菜单 | 显示更多选项 → 7-Zip |
|:---:|:---:|
| ![一级菜单完整截图](docs/modern-26.6.6.13.png) | ![传统菜单完整截图](docs/classic-26.6.6.13.png) |

</details>

## 快速上手

1. **首次安装选 EXE**，双击后选择「一键安装 7-Zip」。安装包已包含 7-Zip，默认保留已有的原版和文件打开方式。
2. **右键单击 ZIP 文件**，展开 **7-Zip**，选择「解压到」即可把内容放进独立文件夹。右键普通文件或文件夹，可直接创建 7z 或 ZIP 压缩包。
3. **需要校验文件时**，选择 **显示更多选项 → 7-Zip → CRC SHA → SHA-256**。传统菜单的命令顺序、图标和层级沿用原版。

安装包使用项目自签名证书。首次安装可能需要管理员确认，请先核对下载来源和校验值。已经通过 MSI 安装的用户，请继续用 MSI 升级、修复或卸载。

[安装与卸载指南](Windows11Menu/INSTALL.md) · [版本说明与下载](https://github.com/yunmengxin0/7zip-win11-menu/releases/latest)

## 一次解开 `.tar.gz`

右键 `project.tar.gz`，选一次「解压到」就能得到里面的文件。两套菜单都不会留下中间的 TAR 文件，区别在于目标文件夹的名称。

| 从哪里打开 | 默认目标文件夹 |
| --- | --- |
| 右键 → 7-Zip | `project\` |
| 右键 → 显示更多选项 → 7-Zip | `project.tar\` |

也可以把复合 TAR 和普通 ZIP、GZ 一起选中，批量解压。普通 `.gz` 仍按单层解压。

<details>
<summary>查看支持一步解压的 15 种后缀</summary>

| 压缩格式 | 文件后缀 |
| --- | --- |
| Gzip | `.tar.gz`　`.tgz`　`.tar.gzip` |
| XZ | `.tar.xz`　`.txz` |
| Bzip2 | `.tar.bz2`　`.tbz2`　`.tbz`　`.tb2`　`.tar.bzip2` |
| Zstandard | `.tar.zst`　`.tzst`　`.tar.zstd` |
| LZMA | `.tar.lzma`　`.tlz` |

</details>

## 常见问题

<details>
<summary>安装后没看到 7-Zip，或者出现了两个入口？</summary>

先关闭旧的资源管理器窗口，再重新打开。若仍有问题，运行 EXE 安装程序，打开「菜单兼容设置」，按需选择「恢复一级菜单」或「仅使用原生传统菜单」。如果同时安装了原版，也可能看到重复入口。

</details>

<details>
<summary>为什么多选后，两个菜单里的解压选项不一样？</summary>

一级菜单检查整个选区。混入文件夹或普通文本时，会收起解压和测试命令。传统菜单沿用原版的前 16 项预览规则。只选中压缩包再试即可。

</details>

<details>
<summary>安装后会改变默认打开方式吗？</summary>

安装程序为 40 种格式添加「打开方式」候选项，保留原有默认程序。想设为默认时，右键文件，选择「打开方式 → 选择其他应用 → 7-Zip → 始终」。

</details>

<details>
<summary>解压中途取消，原来的文件会怎样？</summary>

解压复合 TAR 时，如果已经确认覆盖，程序会在取消或校验失败时尝试恢复原文件。若文件被占用、被其他程序修改或进程被强制结束，可能需要手动恢复。请先核对提示中的路径和备份内容，再处理残留的 `.7z-{GUID}` 文件。

</details>

## 项目文档

[源码构建与发布](docs/build.md) · [菜单对照与性能测试](docs/verification-26.6.6.15.md) · [传统菜单一致性验证](docs/verification-26.6.6.11.md)

本项目基于 Igor Pavlov 的 7-Zip。上游代码保留[原有许可](DOC/License.txt)及 [unRAR 限制](DOC/unRarLicense.txt)。新增脚本、安装器与菜单修改采用 [LGPL-2.1-or-later](DOC/copying.txt)。
