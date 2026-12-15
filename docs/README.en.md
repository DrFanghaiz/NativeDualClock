<div align="center">

<img src="logo.svg" width="64" alt="">

# NativeDualClock

**See local and Beijing time on the Windows taskbar, each with its own date.**

[**Download x64 EXE**](https://github.com/DrFanghaiz/NativeDualClock/releases/latest/download/NativeDualClockPortable.exe) · [Release notes](https://github.com/DrFanghaiz/NativeDualClock/releases/latest) · [简体中文](../README.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="preview-dark.svg">
  <img src="preview-light.svg" width="820" alt="Example showing 21:30 on December 31 in US Eastern time and 10:30 on January 1 in Beijing.">
</picture>

</div>

## Get started

1. Save [NativeDualClockPortable.exe](https://github.com/DrFanghaiz/NativeDualClock/releases/latest/download/NativeDualClockPortable.exe) in a permanent folder and double-click it. Both times appear where the taskbar clock normally sits.
2. Hold <kbd>Shift</kbd> and right-click the clock to open the menu. Select **开机自动启动** to start the app when you sign in.
3. Hover over the clock to see the full date, weekday and time in both places.

The top row follows your Windows time zone. When Windows uses China Standard Time, the top row switches to US Eastern time. The bottom row always shows Beijing. Each row uses its own local date in `HH:mm │ MM/DD` format. The clock labels and menu are in Chinese.

## Everyday controls

| Task | Action |
| --- | --- |
| Pause or resume | Clear **启用双时区显示** in the menu. Use <kbd>Shift</kbd> + right-click again to turn it back on. |
| Check the running clock | Double-click the EXE again or select **打开详细状态面板**. |
| Refresh the display | Select **刷新任务栏时钟**. |
| Open the usual taskbar menu | Right-click the clock without holding Shift. |
| Update | Choose **彻底退出程序**, replace the EXE and launch the new version. |
| Remove the app | Clear **开机自动启动**, choose **彻底退出程序**, then delete the EXE. |

## Compatibility and memory use

NativeDualClock targets **Windows 10 and 11 x64**. It detects the classic Windows taskbar, the Windows 11 taskbar and StartAllBack 3.x x64. It supports multiple monitors and high DPI scaling. Compatibility can vary with Windows and StartAllBack updates.

The v2.2.2 download is **559 KiB**. On one Windows 11 PC with StartAllBack, the runner used **0.73 MiB** of private physical memory and **6.26 MiB** of total working set about 32 seconds after launch. Private memory was about **1.19 MiB** after opening and closing the menu for the first time. These measurements cover the runner only. Explorer hosts the clock component separately.

## Troubleshooting

Open PowerShell in the folder containing the EXE and run these commands to check the current state and taskbar compatibility.

```powershell
.\NativeDualClockPortable.exe --status
.\NativeDualClockPortable.exe --diagnose
```

- **`state=orphaned`** means the runner exited while Explorer retained the clock state. Double-click the EXE to reconnect.
- **Display issues after a Windows or StartAllBack update** — Select **刷新任务栏时钟** to refresh. If the issue persists, restart Windows Explorer and run the diagnostics above.
- **Can't find the menu?** Hold <kbd>Shift</kbd> and right-click the clock digits. The app has no separate tray icon. Double-click the EXE again to open its status panel.

The log is at `%LOCALAPPDATA%\NativeDualClock\runner.log`. When [reporting an issue](https://github.com/DrFanghaiz/NativeDualClock/issues), include your Windows version, taskbar type and diagnostic output. Remove personal details such as your username.

<details>
<summary><strong>Command-line reference</strong></summary>

| Option | Action |
| --- | --- |
| No arguments | Start the app or open the status panel if it is running |
| `--status` | Show process details, taskbar type and sample clock text |
| `--diagnose` | Check local taskbar modules for compatibility |
| `--stop` | Stop the app and restore the system clock |
| `--autostart` | Start the app and enable launch at sign-in |
| `--no-autostart` | Start with the current sign-in preference |
| `--install-autostart` | Enable launch at sign-in only |
| `--uninstall-autostart` | Disable launch at sign-in only |
| `--quiet` | Start silently |
| `--version`, `--help` | Print the version or show help |

</details>

<details>
<summary><strong>How it works and how to build</strong></summary>

The portable app extracts its embedded DLL to `%LOCALAPPDATA%\NativeDualClock\hook-<hash>\` and loads it into the current desktop's `explorer.exe`. The DLL hooks the taskbar's date and time formatting functions. The runner handles menu commands, shutdown and reconnection. It waits for the taskbar to return if it temporarily disappears.

Use PowerShell 7 with LLVM-MinGW's `bin` directory on your `PATH`. Check that `clang++` and `llvm-windres` are available, then run this from the repository root.

```powershell
.\build-portable.ps1 -OutputDirectory .\out
```

The [build script](../build-portable.ps1) runs the [automated checks](../clock-tests.cpp) before producing `out\NativeDualClockPortable.exe`. The checks cover daylight saving transitions, date and year boundaries, layout and taskbar module parsing.

</details>

[MIT License](../LICENSE)
