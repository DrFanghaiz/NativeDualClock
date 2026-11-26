# NativeDualClock · 双时区任务栏时钟

轻量、零外部依赖的 Windows 原生任务栏双时区时钟（纯 C++23 / Win32 API 构建），以单个便携式可执行文件 `NativeDualClockPortable.exe`（约 1.5 MB）交付，常驻内存约 1.5–2 MB、稳态 CPU 占用接近 0%，不需要 Windhawk 或第三方运行时框架。

## 显示效果与智能时区

任务栏时钟呈现为紧凑对称的双行分列排版，字号、字体与亮暗配色完全沿用当前桌面任务栏风格：

```text
美东 21:56 │ 11/25
北京 10:56 │ 11/26
```

* **对称日期避免跨日误读**：上下两行均附带各自时区的 `MM/DD`，跨日、跨月、跨年时区对比一目了然。
* **智能防重复**：当本机系统时区本身设为北京时间（`China Standard Time`）时，上行会自动切换为美东时间（`Eastern Standard Time`）；处于其他时区时自动显示对应双字标签（如 `美西`、`美中`、`伦敦`、`东京`、`首尔`、`悉尼`、`欧洲`、`本地`）。
* **双时区悬停提示**：鼠标悬停在任务栏时钟上时，完整展示两个时区的 `YYYY-MM-DD 周X HH:mm`。

## 跨环境双引擎自适应

在 `explorer.exe` 内自动探测当前桌面环境并动态挂载，**告别硬编码版本偏移表**：

* **Windows 11 原生任务栏**：通过标准/延迟 PE64 导入表动态解析 `SystemTray.dll`（24H2 / 26H2+）或 `Taskbar.View.dll`（21H2–23H2），直接驱动原生 XAML 双行时钟控件。
* **StartAllBack 3.x x64**：动态解析 `StartAllBackX64.dll` 中的 `GetTimeFormatEx`、`GetDateFormatEx` 与 `UxTheme#126` 发光绘制槽位，通吃主流 3.x 版本（升级 StartAllBack 不再失效），支持三列像素级对齐与通知铃铛间距动态防挤压保护。
* **Windows 10 原生任务栏与多显示器**：兼容经典 `TrayClockWClass` 任务栏，并同步枚举刷新主屏 `Shell_TrayWnd` 与所有副屏 `Shell_SecondaryTrayWnd`。

## 快速上手

### 1. 直接使用（推荐）

1. 前往本仓库 [Releases](https://github.com/DrFanghaiz/NativeDualClock/releases) 下载最新的 `NativeDualClockPortable.exe` 并放在任意固定文件夹中。
2. **双击运行**即可在任务栏激活双时区显示（首次运行仅在当前会话生效，不会擅自写入注册表开机启动）。
3. **日常快捷管理（零额外托盘图标）**：
   * 在任务栏时钟区域按住 **`Shift + 右键`**，立即弹出自适应深浅色主题的快捷菜单（普通右键 100% 保留系统原生菜单）：
     * `[✓] 启用双时区显示`：可随时暂停恢复系统单时区，后续仍可通过 `Shift + 右键` 一键重新启用
     * `[✓] 开机自动启动`：一键开启或取消当前用户登录自启
     * `刷新任务栏时钟`
     * `打开详细状态面板...`
     * `彻底退出程序（恢复单时区）`
   * 在程序运行时再次双击 `NativeDualClockPortable.exe`，也可打开图形状态与控制面板。

### 2. 命令行参数

所有输出自动附着当前 `cmd` / `PowerShell` 控制台（UTF-8）：

```text
NativeDualClockPortable.exe                    未运行时启动；已运行时打开详细控制面板
NativeDualClockPortable.exe --autostart        启动并写入当前用户开机自启
NativeDualClockPortable.exe --no-autostart     本次启动不修改开机自启状态
NativeDualClockPortable.exe --status           查看运行状态、当前引擎、模块与宽高详情
NativeDualClockPortable.exe --diagnose         诊断本机原生任务栏及 StartAllBack 兼容性
NativeDualClockPortable.exe --stop             停止运行并恢复系统单时区
NativeDualClockPortable.exe --install-autostart    仅开启当前用户登录自启
NativeDualClockPortable.exe --uninstall-autostart  取消当前用户登录自启
NativeDualClockPortable.exe --quiet            静默运行（开机自启项使用）
NativeDualClockPortable.exe --version / --help 查看版本与帮助
```

## 从源码构建

需要 `x86_64-w64-mingw32` 目标的 LLVM-MinGW 工具链（`clang++`、`llvm-windres`）以及 PowerShell 7：

```powershell
pwsh -File build-portable.ps1 -Compiler <path\to\clang++.exe> -Windres <path\to\llvm-windres.exe>
```

构建脚本会先编译并运行 `clock-tests.cpp` 中的全部 50 项单元测试（涵盖冬夏令时切换、跨日跨年、中国时区自动互换、Tooltip、星期行放行、窄日期防挤压排版、以及合成 PE 导入/延迟导入镜像解析），全部通过后自动内嵌资源并打包生成单文件 `NativeDualClockPortable.exe`。

## 许可证

[MIT License](LICENSE)
