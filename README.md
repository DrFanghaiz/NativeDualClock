<div align="center">

<img src="docs/logo.svg" alt="NativeDualClock Logo" width="88">

# NativeDualClock

**在 Windows 10 / 11 任务栏原生显示双时区时间与各自日历。**<br>
单文件绿色便携 · 零外部依赖 · 自动适配 Windows 原生任务栏与 StartAllBack

[![Latest release](https://img.shields.io/github/v/release/DrFanghaiz/NativeDualClock?label=release&color=2ea043)](../../releases/latest)
[![Downloads](https://img.shields.io/github/downloads/DrFanghaiz/NativeDualClock/total?color=2ea043)](../../releases)
[![Windows 10 / 11](https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-0078D4)](#环境兼容性)
[![Footprint](https://img.shields.io/badge/C%2B%2B23-559%20KiB%20Standalone-57606a)](#从源码构建与自动化测试)
[![License: MIT](https://img.shields.io/github/license/DrFanghaiz/NativeDualClock?color=lightgrey)](LICENSE)

简体中文 · [English](docs/README.en.md)

### [⬇ 下载最新版 NativeDualClockPortable.exe](../../releases/latest)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/preview-dark.svg">
  <img src="docs/preview-light.svg" alt="NativeDualClock 在任务栏、悬停提示及 Shift+右键深浅色菜单中的展示效果" width="820">
</picture>

</div>

---

## 特性亮点

- **跨日一眼辨清** — 上下两行对称展示 `时间 │ MM/DD`，每一行独立计算对应时区的日期。跨零点、跨月或跨年时，再也不会因为只看到本地日期而误读北京时间。
- **双引擎自适应，升级不失效** — 抛弃脆弱的硬编码版本偏移表，改为运行时动态解析 PE64 导入表（与延迟导入表）。同一份程序自动兼容 **Windows 11 原生 XAML 任务栏**、**StartAllBack 3.x x64** 各主流版本以及 **Windows 10 经典任务栏**。
- **中国 / 美东智能防重复** — 当本机系统时区本身设为北京时间（`China Standard Time`）时，上行会自动切换显示美东时间；在其他时区则自动映射两字等宽地区标签（美东、美西、美中、伦敦、东京、首尔、悉尼、欧洲、本地）。
- **零托盘图标，`Shift + 右键` 随时控制** — 不往托盘里塞多余图标。普通右键 100% 保留系统原生菜单；按住 `Shift` 右键点击时钟即可呼出深浅色自适应菜单，随时暂停/恢复、刷新、查看状态或开关开机自启。
- **单文件零依赖** — 内嵌时钟 DLL 的便携程序约 559 KiB，双击即用，无需 Windhawk、.NET 或第三方运行时。
- **极致轻量与无闪烁刷新** — 在一台 Windows 11 x64 + StartAllBack 机器上，启动并稳定后、打开菜单前，后台主进程的独占工作集约 0.73 MiB，总工作集约 6.26 MiB。刷新只更新任务栏。

---

## 方案对比

| 特性对比 | **NativeDualClock** | Windows 原生附加时钟 | Windhawk 时钟插件 | 传统悬浮窗 / 托盘时钟 |
| :--- | :---: | :---: | :---: | :---: |
| 任务栏直接常驻双时区 | ✅ 是 | ❌ 需点击或悬停才可见 | ✅ 是 | ⚠️ 占用额外桌面或托盘空间 |
| 原生外观 / 深浅色主题融合 | ✅ 完全沿用原生字体颜色 | ✅ 原生 | ⚠️ 需随插件适配 | ❌ 常与系统风格割裂 |
| 自动适配 Win11 原生 + StartAllBack | ✅ 双引擎自动识别 | ✅ 原生 | ⚠️ 随任务栏更新易失效 | ✅ 独立绘制 |
| 无需安装系统服务 / 后台框架 | ✅ 单文件绿色运行 | ✅ 系统内置 | ❌ 需驻留 Windhawk 服务 | ⚠️ 部分需安装运行时 |
| 保留原生右键 + `Shift + 右键` 菜单 | ✅ 无缝共存 | ✅ 原生 | ❌ 无快捷开关 | ✅ 独立图标菜单 |

---

## 环境兼容性

| 桌面环境 | 模块探测目标 | 状态 | 适配细节 |
| :--- | :--- | :---: | :--- |
| **Windows 11 24H2 / 26H2+** | `SystemTray.dll` | ✅ 已验证 | 动态挂钩原生 WinUI XAML 双行时钟控件 |
| **Windows 11 21H2 – 23H2** | `Taskbar.View.dll` | ✅ 支持 | 动态解析标准导入表驱动 XAML 时钟 |
| **StartAllBack 3.x (x64)** | `StartAllBackX64.dll` | ✅ 已验证 | 动态解析 3 处 IAT 槽位，支持三列发光对齐与铃铛间距保护 |
| **Windows 10 原生任务栏** | `taskbar.dll` / `explorer.exe` | ✅ 支持 | 兼容经典 `TrayClockWClass` 控件 |
| **多显示器 & 高分屏** | `Shell_SecondaryTrayWnd` | ✅ 支持 | 同步刷新全部副屏任务栏；内置 `PerMonitorV2` DPI 清单 |

> **安全回退机制（Fail-Closed）**：若当前运行在不受支持的第三方任务栏壳层下，程序会在有限次探测后自动记录错误码并安全退出，绝不会无限循环注入或破坏界面布局。

---

## 快速开始

### 1. 安装与运行

1. 前往 [Releases 页面](../../releases/latest) 下载单文件版 `NativeDualClockPortable.exe`，放置到任意固定文件夹中。
2. **双击运行**即可在任务栏启用双时区显示（首次运行仅在当前会话生效，不会擅自修改您的开机启动项）。
3. 若首次从网络下载后弹出 Windows SmartScreen 提示，点击 **“更多信息 → 仍要运行”** 即可（项目无商业代码签名，源码与测试均在本仓库公开）。

### 2. 日常快捷手势

| 操作 | 效果 |
| :--- | :--- |
| **`Shift + 右键` 点击任务栏时钟** | 在光标处弹出自适应深浅色主题控制菜单（暂停/恢复、开机自启、刷新、详细面板、退出） |
| **鼠标悬停任务栏时钟** | 弹出完整双时区提示栏：`YYYY-MM-DD 周X HH:mm` |
| **普通右键点击任务栏时钟** | 100% 保留 Windows / StartAllBack 原生右键菜单 |
| **运行中再次双击 `.exe`** | 打开图形状态与控制面板（查看当前挂载引擎、多屏数量、样式预览及一键启停） |

---

## 工作原理

```mermaid
flowchart LR
    Runner["NativeDualClockPortable.exe<br/>(常驻看护 & 控制面板)"] -->|按内容哈希释放| Cache["%LOCALAPPDATA%\NativeDualClock<br/>hook-hash\NativeDualClockHook.dll"]
    Runner -->|探测并注入| Explorer["explorer.exe<br/>(任务栏 UI 进程)"]
    Explorer -->|动态解析 PE64 导入表| Target{"自动识别任务栏后端"}
    Target -->|已加载 StartAllBackX64| SAB["StartAllBack 引擎<br/>三列对齐发光绘制 + 4空格余量"]
    Target -->|Win11 原生 XAML| W11["Win11 原生引擎<br/>SystemTray.dll / Taskbar.View.dll"]
    Target -->|Win10 经典栏| W10["Win10 原生引擎<br/>TrayClockWClass"]
    Runner <-->|Local\ 命名共享内存 & 事件| Explorer
```

1. **防锁文件热更新**：内嵌 Hook DLL 根据自身字节哈希释放至独立指纹目录，升级版本时自动平滑停止旧版进程并加载新目录 DLL，即使旧版 DLL 仍被 `explorer.exe` 锁定也无需注销或重启资源管理器。
2. **局部鼠标钩子生命周期**：由常驻的看护进程主线程对任务栏 UI 线程挂载 `WH_MOUSE` 钩子，彻底避免远程注入线程退出即被内核回收的问题；按下 `Shift + 右键` 时锁存状态，松键顺序不影响触发。
3. **跨日历与 Tooltip 分流**：钩子层识别 `DATE_LONGDATE` 与纯星期格式（`ddd`/`dddd`），在保证 3 行高任务栏星期行正常的同时，为悬停提示提供完整双时区日期。

---

<details>
<summary><b>命令行参数与状态诊断 (CLI Reference)</b></summary>

GUI 子系统程序已内置控制台自动附着（`AttachConsole` + UTF-8），可在 `cmd` 或 `PowerShell` 中直接查看输出；若从 `Win+R` 无终端运行则自动转为信息弹窗：

```text
NativeDualClockPortable.exe                    未运行时启动；已运行时打开图形控制面板
NativeDualClockPortable.exe --autostart        启动并写入当前用户开机自启
NativeDualClockPortable.exe --no-autostart     本次启动不修改开机自启状态
NativeDualClockPortable.exe --status           输出当前状态、激活引擎、模块、宽高与预览文字
NativeDualClockPortable.exe --diagnose         扫描磁盘上的任务栏与 StartAllBack 模块兼容情况
NativeDualClockPortable.exe --stop             停止双时区并恢复系统单时区
NativeDualClockPortable.exe --install-autostart    仅写入 HKCU\...\Run 登录自启
NativeDualClockPortable.exe --uninstall-autostart  删除登录自启
NativeDualClockPortable.exe --quiet            静默运行（供登录自启调用，出错不弹窗）
NativeDualClockPortable.exe --version / --help 查看版本与说明
```

</details>

<details>
<summary><b>从源码构建与自动化测试 (Build from Source)</b></summary>

**构建环境要求**：
- LLVM-MinGW 工具链（`clang++`、`llvm-windres`，目标 `x86_64-w64-mingw32`，C++23 静态链接）
- PowerShell 7

**一键测试并打包单文件便携版**：
```powershell
pwsh -File build-portable.ps1 -Compiler <path\to\clang++.exe> -Windres <path\to\llvm-windres.exe>
```

构建脚本会先编译并运行 `clock-tests.cpp` 中的 **50 项自动化单元测试**（覆盖美国冬夏令时切换、跨日跨年边界、中国时区自动互换、悬停 Tooltip、星期格式识别、缓冲区契约、窄数字日期防挤压像素校验，以及合成标准/延迟导入 PE64 镜像解析），全部通过后才会生成最终产物。

</details>

<details>
<summary><b>常见问题与排障 (FAQ &amp; Troubleshooting)</b></summary>

1. **日志在哪里查看？**  
   所有启动、挂载后端、暂停/恢复与退出原因均记录在 `%LOCALAPPDATA%\NativeDualClock\runner.log`（超过 256 KB 自动轮转为 `runner.old.log`）。
2. **更新 StartAllBack 或系统更新后需要重启吗？**  
   升级 StartAllBack 后请重启一次资源管理器以使磁盘 DLL 与内存一致；随后运行 `NativeDualClockPortable.exe --diagnose` 即可确认新版本的 IAT 槽位是否已就绪。
3. **提示 `stop=denied` 或无法注入怎么处理？**  
   请确保不是在低完整性受限沙箱或与当前桌面权限不匹配的终端中启动，直接在正常用户桌面会话双击运行即可。
4. **为什么只复制 `NativeDualClockPortable.exe` 到其他电脑就能用？**  
   编译器以 `-static` 静态链接标准库，且 Hook DLL 已作为 `RCDATA` 内置在资源段中，首次运行时会自动释放至目标电脑的本地缓存目录。

</details>

---

## 许可证

本项目基于 [MIT License](LICENSE) 开源。
