<div align="center">

<img src="logo.svg" alt="NativeDualClock Logo" width="88">

# NativeDualClock

**Dual-timezone clock with per-zone calendar dates directly in the Windows 10 / 11 taskbar.**<br>
Single portable executable · Zero external dependencies · Adaptive Windows Native &amp; StartAllBack engines

[![Latest release](https://img.shields.io/github/v/release/DrFanghaiz/NativeDualClock?label=release&color=2ea043)](../../../releases/latest)
[![Downloads](https://img.shields.io/github/downloads/DrFanghaiz/NativeDualClock/total?color=2ea043)](../../../releases)
[![Windows 10 / 11](https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-0078D4)](#compatibility)
[![Footprint](https://img.shields.io/badge/C%2B%2B23-559%20KiB%20Standalone-57606a)](#build-from-source)
[![License: MIT](https://img.shields.io/github/license/DrFanghaiz/NativeDualClock?color=lightgrey)](../LICENSE)

[简体中文](../README.md) · English

### [⬇ Download NativeDualClockPortable.exe](../../../releases/latest)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="preview-dark.svg">
  <img src="preview-light.svg" alt="NativeDualClock preview on Windows taskbar with tooltip and Shift+Right-Click menu" width="820">
</picture>

</div>

---

## Features

- **Cross-day clarity at a glance** — Renders two symmetrical, column-aligned rows (`Time │ MM/DD`) where each row carries its own calendar date, preventing midnight/date misreads across timezones.
- **Dual-engine auto-adaptation** — Uses a runtime PE64 Import &amp; Delay-Import resolver instead of brittle hardcoded offsets. Supports **Windows 11 native XAML taskbar**, **StartAllBack 3.x x64** builds, and **Windows 10 classic taskbar** seamlessly.
- **Smart anti-duplication** — Automatically switches the top row to US Eastern time when the host system timezone itself is set to China Standard Time (`CST`), and maps concise 2-character labels for other major timezones.
- **Zero tray clutter (`Shift + Right-Click` menu)** — Keeps normal right-clicks 100% native while letting you hold `Shift` and right-click the taskbar clock for a dark-mode-aware popup menu (pause/resume, autostart toggle, refresh, status dialog, full exit).
- **Single-file portable delivery** — The portable executable includes the clock DLL and is about 559 KiB. It runs without Windhawk, .NET, or third-party runtimes.
- **Negligible footprint** — On one Windows 11 x64 + StartAllBack machine, the idle runner used about 0.73 MiB of private working set and 6.26 MiB of total working set before the menu was opened.

---

## Comparison

| Capability | **NativeDualClock** | Built-in Additional Clocks | Windhawk Mods | Floating / Tray Clocks |
| :--- | :---: | :---: | :---: | :---: |
| Always visible in taskbar | ✅ Yes | ❌ Hover / flyout only | ✅ Yes | ⚠️ Extra window or tray icon |
| Native font &amp; light/dark theme | ✅ Native | ✅ Native | ⚠️ Theme-dependent | ❌ Separate window styling |
| Win11 Native + StartAllBack | ✅ Auto-detects both | ✅ Native | ⚠️ Breaks on updates | ✅ Standalone |
| Zero background service/framework | ✅ Single `.exe` | ✅ Built-in | ❌ Requires Windhawk daemon | ⚠️ Often needs runtime |
| Keeps native right-click menu | ✅ `Shift + Right-Click` | ✅ Native | ❌ None | ✅ Tray icon menu |

---

## Compatibility

| Environment | Hooked Module | Status | Notes |
| :--- | :--- | :---: | :--- |
| **Windows 11 24H2 / 26H2+** | `SystemTray.dll` | ✅ Verified | Drives native WinUI XAML two-line clock text blocks |
| **Windows 11 21H2 – 23H2** | `Taskbar.View.dll` | ✅ Supported | Dynamic PE IAT resolution on XAML taskbar module |
| **StartAllBack 3.x (x64)** | `StartAllBackX64.dll` | ✅ Verified | Dynamic 3-slot IAT hook with 3-column glow alignment &amp; right-margin guard |
| **Windows 10 Native Taskbar** | `taskbar.dll` / `explorer.exe` | ✅ Supported | Classic `TrayClockWClass` support |
| **Multi-monitor &amp; High-DPI** | `Shell_SecondaryTrayWnd` | ✅ Supported | Refreshes secondary monitors; embedded `PerMonitorV2` manifest |

---

## Quick Start

1. Download `NativeDualClockPortable.exe` from **[Releases](../../../releases/latest)** and place it in a permanent folder.
2. **Double-click** to enable dual-timezone display (first launch leaves startup registry untouched unless opted in).
3. If Windows SmartScreen warns on an unsigned binary, choose **More info → Run anyway**.

| Gesture | Action |
| :--- | :--- |
| **`Shift + Right-Click` on the clock** | Opens quick control menu (Pause/Resume toggle, Autostart, Refresh, Status Dialog, Exit) |
| **Hover over the clock** | Displays full `YYYY-MM-DD` and weekday for both timezones |
| **Normal Right-Click on the clock** | Preserves the stock Windows / StartAllBack taskbar menu |
| **Double-click `.exe` while running** | Opens the graphical TaskDialog control panel |

---

## Architecture

```mermaid
flowchart LR
    Runner["NativeDualClockPortable.exe<br/>(Watchdog &amp; UI Host)"] -->|Extracts by byte hash| Cache["%LOCALAPPDATA%\NativeDualClock<br/>hook-hash\NativeDualClockHook.dll"]
    Runner -->|Attaches &amp; hooks| Explorer["explorer.exe<br/>(Taskbar UI Process)"]
    Explorer -->|Dynamic PE64 IAT Resolver| Target{"Backend Auto-Detection"}
    Target -->|StartAllBackX64.dll| SAB["StartAllBack Engine<br/>3-column glow layout"]
    Target -->|Win11 XAML| W11["Win11 Native Engine<br/>SystemTray.dll / Taskbar.View.dll"]
    Target -->|Win10 Classic| W10["Win10 Native Engine<br/>TrayClockWClass"]
    Runner <-->|Local\ Shared Memory &amp; Events| Explorer
```

---

<details>
<summary><b>CLI Reference</b></summary>

All CLI commands attach to the parent console automatically (UTF-8) or fall back to a message box when launched without a console:

```text
NativeDualClockPortable.exe                    Start if stopped; open status panel if running
NativeDualClockPortable.exe --autostart        Start and enable per-user HKCU Run autostart
NativeDualClockPortable.exe --no-autostart     Start without modifying autostart registry
NativeDualClockPortable.exe --status           Print state, active backend, module & dimensions
NativeDualClockPortable.exe --diagnose         Inspect taskbar / StartAllBack PE import compatibility
NativeDualClockPortable.exe --stop             Stop dual-clock and restore native single timezone
NativeDualClockPortable.exe --install-autostart    Enable HKCU Run autostart only
NativeDualClockPortable.exe --uninstall-autostart  Remove HKCU Run autostart
NativeDualClockPortable.exe --quiet            Suppress failure dialogs (used by autostart)
NativeDualClockPortable.exe --version / --help Show version and usage
```

</details>

<details>
<summary><b>Build from Source</b></summary>

Requires **LLVM-MinGW** (`clang++`, `llvm-windres`, target `x86_64-w64-mingw32`, C++23 static) and **PowerShell 7**:

```powershell
pwsh -File build-portable.ps1 -Compiler <path\to\clang++.exe> -Windres <path\to\llvm-windres.exe>
```

The build script compiles and runs all **50 unit tests** in `clock-tests.cpp` (covering DST transitions, cross-day/year boundaries, China/Eastern auto-swap, tooltips, weekday pass-through, narrow-date anti-clipping layout math, and synthetic PE import/delay-import parsing) before embedding the hook DLL into `NativeDualClockPortable.exe`.

</details>

## License

[MIT License](../LICENSE)
