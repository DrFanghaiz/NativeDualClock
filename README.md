<div align="center">

<img src="docs/logo.svg" width="64" alt="">

# NativeDualClock

**在 Windows 任务栏同时看本地时间和北京时间，每一行都有自己的日期。**

[**下载 Windows x64 便携版**](https://github.com/DrFanghaiz/NativeDualClock/releases/latest/download/NativeDualClockPortable.exe) · [版本说明](https://github.com/DrFanghaiz/NativeDualClock/releases/latest) · [English](docs/README.en.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/preview-dark.svg">
  <img src="docs/preview-light.svg" width="820" alt="跨日显示示意图。美东 12 月 31 日 21:30，北京已是 1 月 1 日 10:30。">
</picture>

</div>

## 开始使用

1. 将 [NativeDualClockPortable.exe](https://github.com/DrFanghaiz/NativeDualClock/releases/latest/download/NativeDualClockPortable.exe) 放到固定文件夹，双击运行。任务栏时钟会显示两行时间。
2. 按住 <kbd>Shift</kbd>，右键点击任务栏时钟，打开控制菜单。需要每次登录时运行，就勾选 **开机自动启动**。
3. 将鼠标悬停在时钟上，查看两地的完整年月日、星期和时间。

上行跟随 Windows 系统时区，下行固定显示北京。系统时区设为中国标准时间时，上行自动显示美东时间。两行都使用 24 小时制，日期按月、日排列。

## 日常操作

| 想做什么 | 操作 |
| --- | --- |
| 暂时恢复单时区 | 取消勾选 **启用双时区显示**。要恢复双时钟，用 <kbd>Shift</kbd> + 右键打开菜单，重新勾选。 |
| 查看运行状态 | 再次双击程序，或在快捷菜单中选择 **打开详细状态面板**。 |
| 手动更新显示 | 选择 **刷新任务栏时钟**。 |
| 打开系统原有菜单 | 直接右键点击时钟。 |
| 更新版本 | 选择 **彻底退出程序**，用新版替换原文件，再双击启动。 |
| 移除程序 | 先取消 **开机自动启动**，再选择 **彻底退出程序**，最后删除 EXE。 |

## 兼容性与资源占用

适用于 **Windows 10 / 11 x64**。程序自动识别 Windows 经典任务栏、Windows 11 原生任务栏和 StartAllBack 3.x x64，支持多显示器和高 DPI 缩放。Windows 与 StartAllBack 更新后，实际兼容性取决于任务栏组件版本。

v2.2.2 便携版大小为 **559 KiB**。在一台使用 StartAllBack 的 Windows 11 电脑上，启动约 32 秒后，后台主进程的独占物理内存为 **0.73 MiB**，总工作集为 **6.26 MiB**。首次打开并关闭菜单后，独占物理内存约为 **1.19 MiB**。这些数值只统计后台主进程，资源管理器中加载的组件另计。

## 时钟没有按预期显示？

在程序所在文件夹打开 PowerShell，查看当前状态和任务栏兼容性。

```powershell
.\NativeDualClockPortable.exe --status
.\NativeDualClockPortable.exe --diagnose
```

- **显示 `state=orphaned`**　后台进程已退出，资源管理器仍保留时钟状态。重新双击程序即可尝试恢复连接。
- **更新系统或 StartAllBack 后显示异常**　先尝试 **刷新任务栏时钟**。如果仍有问题，重新启动资源管理器，再运行上面的诊断命令。
- **找不到控制菜单**　请在时钟数字上按 <kbd>Shift</kbd> + 右键。程序没有独立的托盘图标，也可再次双击 EXE 打开状态面板。

运行日志位于 `%LOCALAPPDATA%\NativeDualClock\runner.log`。反馈问题时，请附上系统版本、任务栏类型和诊断结果，并隐去用户名等个人信息。[提交问题](https://github.com/DrFanghaiz/NativeDualClock/issues)

<details>
<summary><strong>全部命令行参数</strong></summary>

| 参数 | 用途 |
| --- | --- |
| 无参数 | 启动程序，已运行时打开状态面板 |
| `--status` | 查看进程、任务栏类型和时钟文字样本 |
| `--diagnose` | 检查本机任务栏模块的兼容性 |
| `--stop` | 停止程序并恢复系统时钟 |
| `--autostart` | 启动并启用当前用户登录自启 |
| `--no-autostart` | 本次启动保留现有自启设置 |
| `--install-autostart` | 仅启用登录自启 |
| `--uninstall-autostart` | 仅取消登录自启 |
| `--quiet` | 静默启动 |
| `--version`、`--help` | 分别查看版本和帮助 |

</details>

<details>
<summary><strong>工作原理与源码构建</strong></summary>

便携程序将内嵌 DLL 解压到 `%LOCALAPPDATA%\NativeDualClock\hook-<指纹>\`，加载到当前桌面的 `explorer.exe`，通过任务栏的时间和日期格式化接口显示双时钟。后台进程负责快捷菜单、退出和重新连接。任务栏暂时不可用时，程序会等待它恢复。

在 PowerShell 7 中，将 LLVM-MinGW 的 `bin` 目录加入 `PATH`，确认可以调用 `clang++` 和 `llvm-windres`，然后在仓库根目录运行以下命令。

```powershell
.\build-portable.ps1 -OutputDirectory .\out
```

[构建脚本](build-portable.ps1) 先执行 [自动化测试](clock-tests.cpp)，通过后生成 `out\NativeDualClockPortable.exe`。测试覆盖夏令时切换、跨日跨年、日期排版和任务栏模块解析。

</details>

[MIT 许可证](LICENSE)
