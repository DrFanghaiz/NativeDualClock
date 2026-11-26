#include "clock-time.hpp"
#include "clock-protocol.hpp"
#include "clock-layout.hpp"
#include "clock-profiles.hpp"
#include <algorithm>
#include <atomic>

namespace {

using DateFormat = decltype(&GetDateFormatEx);
DateFormat originalDateFormat = GetDateFormatEx;

ClockStatus* status = nullptr;
// Keep the named section alive across runner restarts; the DLL stays pinned in Explorer.
HANDLE statusMapping = nullptr;
std::atomic<bool> active{false};
std::atomic<bool> menuHookArmed{false};
std::atomic<bool> shiftRightDown{false};
std::atomic<LONG> activeBackend{backendNone};
SRWLOCK controlLock = SRWLOCK_INIT;

struct ModuleRange {
    HMODULE handle = nullptr;
    uintptr_t base = 0;
    size_t size = 0;
};

struct InstalledSlot {
    PVOID volatile* slot = nullptr;
    PVOID original = nullptr;
    PVOID replacement = nullptr;
};

ModuleRange hookedModules[3]{};
size_t hookedModuleCount = 0;
InstalledSlot installedSlots[6]{};
size_t installedSlotCount = 0;
DWORD trackedExplorerPid = 0;
DWORD attachAttempts = 0;
bool selfPinned = false;

bool PointInClockChild(HWND root, POINT pt) {
    bool hit = false;
    struct Probe {
        POINT pt;
        bool* hit;
    } probe{pt, &hit};
    EnumChildWindows(root, [](HWND child, LPARAM lp) -> BOOL {
        wchar_t cls[64]{};
        if (GetClassNameW(child, cls, ARRAYSIZE(cls)) > 0 &&
            (wcscmp(cls, L"TrayClockWClass") == 0 || wcscmp(cls, L"ClockButton") == 0)) {
            RECT rc{};
            if (GetWindowRect(child, &rc) && PtInRect(&rc, reinterpret_cast<Probe*>(lp)->pt)) {
                *reinterpret_cast<Probe*>(lp)->hit = true;
                return FALSE;
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&probe));
    return hit;
}

bool IsClockHit(HWND hwnd, POINT pt) {
    if (!hwnd) return false;
    wchar_t cls[64]{};
    if (GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) > 0) {
        if (wcscmp(cls, L"TrayClockWClass") == 0 || wcscmp(cls, L"ClockButton") == 0) {
            return true;
        }
    }
    if (HWND parent = GetParent(hwnd)) {
        if (GetClassNameW(parent, cls, ARRAYSIZE(cls)) > 0 &&
            (wcscmp(cls, L"TrayClockWClass") == 0 || wcscmp(cls, L"ClockButton") == 0)) {
            return true;
        }
    }
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (root && GetClassNameW(root, cls, ARRAYSIZE(cls)) > 0 &&
        (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0)) {
        if (PointInClockChild(root, pt)) return true;
        // Windows 11 Native XAML taskbar does not expose TrayClockWClass; match the rightmost clock area.
        if (activeBackend.load(std::memory_order_relaxed) == backendWin11Native) {
            RECT rect{};
            if (GetWindowRect(root, &rect)) {
                int width = rect.right - rect.left;
                int clockZone = width > 240 ? 220 : width / 3;
                if (pt.x >= rect.right - clockZone && pt.x <= rect.right &&
                    pt.y >= rect.top && pt.y <= rect.bottom) {
                    return true;
                }
            }
        }
    }
    return false;
}

void CopyBoundedWide(wchar_t* dest, size_t capacity, PCWSTR src, size_t srcChars) {
    if (!dest || capacity == 0) return;
    if (!src) {
        dest[0] = L'\0';
        return;
    }
    size_t count = std::min(srcChars, capacity - 1);
    if (count > 0) wmemcpy(dest, src, count);
    dest[count] = L'\0';
}

void RecordError(DWORD error) {
    if (!status) return;
    InterlockedExchange(&status->error, static_cast<LONG>(error));
    InterlockedExchange(&status->state, failed);
}

bool IsCallerInHookedModule(uintptr_t caller) {
    for (size_t i = 0; i < hookedModuleCount; ++i) {
        uintptr_t base = hookedModules[i].base;
        size_t size = hookedModules[i].size;
        if (base != 0 && caller >= base && (caller - base) < size) return true;
    }
    return false;
}

bool IsSystemModuleTarget(PVOID address) {
    if (!address) return false;
    HMODULE owner = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<PCWSTR>(address), &owner) || !owner) {
        return false;
    }
    wchar_t modulePath[MAX_PATH]{};
    wchar_t winDir[MAX_PATH]{};
    DWORD modLen = GetModuleFileNameW(owner, modulePath, ARRAYSIZE(modulePath));
    UINT winLen = GetWindowsDirectoryW(winDir, ARRAYSIZE(winDir));
    if (!modLen || modLen >= ARRAYSIZE(modulePath) || !winLen || winLen >= ARRAYSIZE(winDir)) {
        return false;
    }
    return _wcsnicmp(modulePath, winDir, winLen) == 0 &&
           (modulePath[winLen] == L'\\' || modulePath[winLen] == L'/');
}

int WINAPI ClockTimeFormat(PCWSTR locale, DWORD flags, const SYSTEMTIME* sample,
                           PCWSTR format, PWSTR output, int capacity) {
    uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (!active.load(std::memory_order_acquire) || !IsCallerInHookedModule(caller) || format != nullptr) {
        return originalTimeFormat(locale, flags, sample, format, output, capacity);
    }
    // StartAllBack's hover-tooltip queries GetTimeFormatEx with sample != null and capacity < 64
    // (specifically 40); leave it as native time so the tooltip isn't duplicated.
    if (activeBackend.load(std::memory_order_relaxed) == backendStartAllBack &&
        sample != nullptr && capacity > 0 && capacity < 64) {
        return originalTimeFormat(locale, flags, sample, format, output, capacity);
    }

    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    DYNAMIC_TIME_ZONE_INFORMATION zone{};
    bool padRight = (activeBackend.load(std::memory_order_relaxed) == backendStartAllBack);
    int result = GetCachedSystemZone(zone)
                     ? FormatClockRow(utc, zone, false, padRight, output, capacity)
                     : 0;
    if (!result) {
        return originalTimeFormat(locale, flags, sample, format, output, capacity);
    }

    if (status) {
        LONG bit = (output && capacity > 0) ? 1 : 2;
        if (bit == 1 && !(InterlockedCompareExchange(&status->observed, 0, 0) & 1)) {
            CopyBoundedWide(status->firstTopText, ARRAYSIZE(status->firstTopText),
                            output, static_cast<size_t>(result - 1));
        }
        InterlockedOr(&status->observed, bit);
    }
    return result;
}

int WINAPI ClockDateFormat(PCWSTR locale, DWORD flags, const SYSTEMTIME* sample,
                           PCWSTR format, PWSTR output, int capacity, PCWSTR calendar) {
    uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (!active.load(std::memory_order_acquire) || !IsCallerInHookedModule(caller)) {
        return originalDateFormat(locale, flags, sample, format, output, capacity, calendar);
    }

    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    DYNAMIC_TIME_ZONE_INFORMATION zone{};
    if (!GetCachedSystemZone(zone)) {
        return originalDateFormat(locale, flags, sample, format, output, capacity, calendar);
    }

    // Hover tooltip long-date query: show full YYYY-MM-DD + weekday for both timezones.
    if (flags & DATE_LONGDATE) {
        int tip = FormatClockTooltip(utc, zone, output, capacity);
        if (tip > 0) {
            if (status) InterlockedOr(&status->observed, 64);
            return tip;
        }
        return originalDateFormat(locale, flags, sample, format, output, capacity, calendar);
    }

    // Preserve native weekday row ("ddd" / "dddd") on 3-line tall taskbars.
    if (IsWeekdayOnlyFormat(format)) {
        return originalDateFormat(locale, flags, sample, format, output, capacity, calendar);
    }

    bool padRight = (activeBackend.load(std::memory_order_relaxed) == backendStartAllBack);
    int result = FormatClockRow(utc, zone, true, padRight, output, capacity);
    if (!result) {
        return originalDateFormat(locale, flags, sample, format, output, capacity, calendar);
    }

    if (status) {
        LONG bit = (output && capacity > 0) ? 8 : 16;
        if (bit == 8 && !(InterlockedCompareExchange(&status->observed, 0, 0) & 8)) {
            CopyBoundedWide(status->firstBottomText, ARRAYSIZE(status->firstBottomText),
                            output, static_cast<size_t>(result - 1));
        }
        InterlockedOr(&status->observed, bit);
    }
    return result;
}

int WINAPI ClockDraw(HDC dc, PCWSTR text, int count, RECT* bounds, UINT flags,
                     COLORREF color, COLORREF glow, UINT glowSize, UINT intensity,
                     BOOL premultiply, ULONG_PTR callback, LPARAM parameter) {
    uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (active.load(std::memory_order_acquire) &&
        activeBackend.load(std::memory_order_relaxed) == backendStartAllBack &&
        IsCallerInHookedModule(caller) && text && bounds && !(flags & DT_CALCRECT)) {
        std::wstring_view row(text, count < 0 ? wcslen(text) : static_cast<size_t>(count));
        size_t divider = 0;
        bool isBottom = false;
        if (IsFormattedClockRow(row, divider, isBottom)) {
            int result = DrawClockRow(dc, row, divider, *bounds, flags, color, glow,
                                      glowSize, intensity, premultiply, callback, parameter);
            if (result != -1) {
                if (status) InterlockedOr(&status->observed, isBottom ? 32 : 4);
                return result;
            }
        }
    }
    return originalGlow(dc, text, count, bounds, flags, color, glow, glowSize,
                        intensity, premultiply, callback, parameter);
}

bool WriteSlotPointer(PVOID volatile* slot, PVOID expected, PVOID replacement) {
    DWORD protection = 0;
    if (!VirtualProtect(const_cast<PVOID*>(slot), sizeof(PVOID), PAGE_READWRITE, &protection)) {
        RecordError(GetLastError());
        return false;
    }
    PVOID previous = InterlockedCompareExchangePointer(slot, replacement, expected);
    DWORD ignored = 0;
    VirtualProtect(const_cast<PVOID*>(slot), sizeof(PVOID), protection, &ignored);
    if (previous != expected) {
        RecordError(ERROR_BUSY);
        return false;
    }
    return true;
}

void RollbackSlots() {
    for (size_t i = installedSlotCount; i > 0; --i) {
        const auto& item = installedSlots[i - 1];
        if (item.slot && *item.slot == item.replacement) {
            WriteSlotPointer(item.slot, item.replacement, item.original);
        }
    }
    installedSlotCount = 0;
    hookedModuleCount = 0;
}

bool StageAndInstallSlot(PVOID volatile* slot, PVOID replacement, PVOID& capturedOriginal) {
    if (!slot || installedSlotCount >= ARRAYSIZE(installedSlots)) {
        RecordError(ERROR_INTERNAL_ERROR);
        return false;
    }
    PVOID current = *slot;
    if (current == replacement) {
        // Idempotent re-entry on the same pinned hook DLL.
        for (size_t i = 0; i < installedSlotCount; ++i) {
            if (installedSlots[i].slot == slot) {
                capturedOriginal = installedSlots[i].original;
                return true;
            }
        }
        RecordError(ERROR_BUSY);
        return false;
    }
    if (!IsSystemModuleTarget(current)) {
        RecordError(ERROR_BUSY);
        return false;
    }
    if (!WriteSlotPointer(slot, current, replacement)) return false;
    capturedOriginal = current;
    installedSlots[installedSlotCount++] = {slot, current, replacement};
    return true;
}

BOOL CALLBACK RefreshClockChildrenProc(HWND child, LPARAM) {
    wchar_t className[64]{};
    if (GetClassNameW(child, className, ARRAYSIZE(className)) > 0) {
        if (wcscmp(className, L"TrayClockWClass") == 0 || wcscmp(className, L"ClockButton") == 0) {
            DWORD_PTR ignored = 0;
            SendMessageTimeoutW(child, WM_SETTINGCHANGE, SPI_SETNONCLIENTMETRICS, 0,
                                SMTO_ABORTIFHUNG, 1000, &ignored);
            SendMessageTimeoutW(child, WM_TIMECHANGE, 0, 0, SMTO_ABORTIFHUNG, 1000, &ignored);
        }
    }
    return TRUE;
}

bool HasClassicClockChild(HWND taskbar) {
    if (!taskbar) return false;
    HWND tray = FindWindowExW(taskbar, nullptr, L"TrayNotifyWnd", nullptr);
    if (tray && FindWindowExW(tray, nullptr, L"TrayClockWClass", nullptr)) return true;
    bool found = false;
    EnumChildWindows(taskbar, [](HWND hwnd, LPARAM lparam) -> BOOL {
        wchar_t cls[64]{};
        if (GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) > 0 && wcscmp(cls, L"TrayClockWClass") == 0) {
            *reinterpret_cast<bool*>(lparam) = true;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

void RefreshSingleTaskbar(HWND taskbar) {
    if (!taskbar) return;
    EnumChildWindows(taskbar, RefreshClockChildrenProc, 0);
    DWORD_PTR ignored = 0;
    SendMessageTimeoutW(taskbar, WM_TIMECHANGE, 0, 0, SMTO_ABORTIFHUNG, 1000, &ignored);
    RECT rect{};
    if (GetClientRect(taskbar, &rect)) {
        SendMessageTimeoutW(taskbar, WM_SIZE, SIZE_RESTORED,
                            MAKELPARAM(rect.right - rect.left, rect.bottom - rect.top),
                            SMTO_ABORTIFHUNG, 1000, &ignored);
    }
    RedrawWindow(taskbar, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}

void RefreshAllTaskbars() {
    DYNAMIC_TIME_ZONE_INFORMATION zone{};
    GetCachedSystemZone(zone, true);

    LONG monitors = 0;
    if (HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr)) {
        RefreshSingleTaskbar(primary);
        ++monitors;
    }
    HWND secondary = nullptr;
    while ((secondary = FindWindowExW(nullptr, secondary, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
        RefreshSingleTaskbar(secondary);
        ++monitors;
    }

    if (status) InterlockedExchange(&status->monitorCount, monitors);
}

bool HookTargetModule(HMODULE mod, bool requireGlowDraw) {
    if (!mod || hookedModuleCount >= ARRAYSIZE(hookedModules)) return false;
    const auto* base = reinterpret_cast<const BYTE*>(mod);
    ClockImportSlots slots{};
    if (!ResolveLoadedModuleImports(base, slots)) return false;
    if (requireGlowDraw && !slots.HasStartAllBackSet()) return false;

    PVOID timeOrig = nullptr;
    PVOID dateOrig = nullptr;
    PVOID drawOrig = nullptr;

    auto* timeSlot = reinterpret_cast<PVOID volatile*>(const_cast<BYTE*>(base) + slots.timeSlotRva);
    auto* dateSlot = reinterpret_cast<PVOID volatile*>(const_cast<BYTE*>(base) + slots.dateSlotRva);
    if (!StageAndInstallSlot(timeSlot, reinterpret_cast<PVOID>(&ClockTimeFormat), timeOrig)) return false;
    if (!StageAndInstallSlot(dateSlot, reinterpret_cast<PVOID>(&ClockDateFormat), dateOrig)) return false;

    if (requireGlowDraw) {
        auto* drawSlot = reinterpret_cast<PVOID volatile*>(const_cast<BYTE*>(base) + slots.drawSlotRva);
        if (!StageAndInstallSlot(drawSlot, reinterpret_cast<PVOID>(&ClockDraw), drawOrig)) return false;
        originalGlow = reinterpret_cast<GlowDraw>(drawOrig);
    }

    originalTimeFormat = reinterpret_cast<TimeFormat>(timeOrig);
    originalDateFormat = reinterpret_cast<DateFormat>(dateOrig);
    hookedModules[hookedModuleCount++] = {mod, reinterpret_cast<uintptr_t>(base), slots.imageSize};
    return true;
}

bool EnsureSelfPinned() {
    if (selfPinned) return true;
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<PCWSTR>(&ClockTimeFormat), &pinned)) {
        RecordError(GetLastError());
        return false;
    }
    selfPinned = true;
    return true;
}

bool ActiveModulesStillLoaded() {
    if (hookedModuleCount == 0) return false;
    for (size_t i = 0; i < hookedModuleCount; ++i) {
        HMODULE current = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<PCWSTR>(hookedModules[i].base), &current) ||
            current != hookedModules[i].handle) {
            return false;
        }
    }
    return true;
}

void StartClock(HWND taskbar) {
    DWORD currentPid = GetCurrentProcessId();
    if (trackedExplorerPid != currentPid) {
        trackedExplorerPid = currentPid;
        attachAttempts = 0;
    }

    if (active.load(std::memory_order_acquire)) {
        if (ActiveModulesStillLoaded()) {
            InterlockedExchange(&status->error, 0);
            InterlockedExchange(&status->state, running);
            RefreshAllTaskbars();
            return;
        }
        // Target module was unloaded/reloaded at a new base address; reset before re-hooking.
        active.store(false, std::memory_order_release);
        installedSlotCount = 0;
        hookedModuleCount = 0;
    }

    if (!EnsureBuiltinZones()) {
        RecordError(GetLastError());
        return;
    }
    if (!EnsureSelfPinned()) return;
    menuHookArmed.store(true, std::memory_order_release);

    if (status->desired != startClock) {
        InterlockedExchange(&status->state, stopped);
        return;
    }

    bool classicClockPresent = HasClassicClockChild(taskbar);
    HMODULE sabModule = GetModuleHandleW(L"StartAllBackX64.dll");

    // Backend 1: StartAllBack (any x64 3.x build whose PE imports include GetTimeFormatEx,
    // GetDateFormatEx, and UxTheme#126, when StartAllBack's classic clock window is active).
    if (sabModule && classicClockPresent) {
        if (HookTargetModule(sabModule, true)) {
            activeBackend.store(backendStartAllBack, std::memory_order_release);
            CopyBoundedWide(status->moduleName, ARRAYSIZE(status->moduleName), L"StartAllBackX64.dll", 19);
            InterlockedExchange(&status->backend, backendStartAllBack);
            active.store(true, std::memory_order_release);
            InterlockedExchange(&status->error, 0);
            InterlockedExchange(&status->state, running);
            RefreshAllTaskbars();
            return;
        }
        RollbackSlots();
        if (status->state == failed) return;
    }

    // Backend 2: Windows 11 Native XAML Taskbar (SystemTray.dll on 24H2+/26H2, Taskbar.View.dll on 21H2-23H2).
    static constexpr PCWSTR win11Candidates[] = {L"SystemTray.dll", L"Taskbar.View.dll"};
    PCWSTR primaryWin11Name = nullptr;
    for (PCWSTR candidate : win11Candidates) {
        if (HMODULE mod = GetModuleHandleW(candidate)) {
            ClockImportSlots check{};
            if (ResolveLoadedModuleImports(reinterpret_cast<const BYTE*>(mod), check)) {
                if (HookTargetModule(mod, false)) {
                    if (!primaryWin11Name) primaryWin11Name = candidate;
                } else {
                    RollbackSlots();
                    if (status->state == failed) return;
                }
            }
        }
    }
    if (hookedModuleCount > 0 && primaryWin11Name) {
        activeBackend.store(backendWin11Native, std::memory_order_release);
        CopyBoundedWide(status->moduleName, ARRAYSIZE(status->moduleName),
                        primaryWin11Name, wcslen(primaryWin11Name));
        InterlockedExchange(&status->backend, backendWin11Native);
        active.store(true, std::memory_order_release);
        InterlockedExchange(&status->error, 0);
        InterlockedExchange(&status->state, running);
        RefreshAllTaskbars();
        return;
    }

    // Backend 3: Windows 10 / Classic Native TrayClockWClass without StartAllBack.
    if (classicClockPresent && !sabModule) {
        struct ClassicCandidate { HMODULE handle; PCWSTR label; };
        const ClassicCandidate classicCandidates[] = {
            {GetModuleHandleW(L"taskbar.dll"), L"taskbar.dll"},
            {GetModuleHandleW(L"ExplorerFrame.dll"), L"ExplorerFrame.dll"},
            {GetModuleHandleW(nullptr), L"explorer.exe"},
        };
        for (const auto& candidate : classicCandidates) {
            if (!candidate.handle) continue;
            ClockImportSlots check{};
            if (ResolveLoadedModuleImports(reinterpret_cast<const BYTE*>(candidate.handle), check)) {
                if (HookTargetModule(candidate.handle, false)) {
                    activeBackend.store(backendWin10Native, std::memory_order_release);
                    CopyBoundedWide(status->moduleName, ARRAYSIZE(status->moduleName),
                                    candidate.label, wcslen(candidate.label));
                    InterlockedExchange(&status->backend, backendWin10Native);
                    active.store(true, std::memory_order_release);
                    InterlockedExchange(&status->error, 0);
                    InterlockedExchange(&status->state, running);
                    RefreshAllTaskbars();
                    return;
                }
                RollbackSlots();
                if (status->state == failed) return;
            }
        }
    }

    // Explorer may still be loading taskbar modules right after sign-in; bound retries so we
    // never spin CreateRemoteThread indefinitely on an unsupported shell replacement.
    ++attachAttempts;
    if (attachAttempts >= 10) {
        RecordError(ERROR_MOD_NOT_FOUND);
    }
}

bool RestoreInstalledSlots() {
    bool restored = true;
    for (size_t i = installedSlotCount; i > 0; --i) {
        const auto& item = installedSlots[i - 1];
        if (item.slot && *item.slot == item.replacement) {
            if (!WriteSlotPointer(item.slot, item.replacement, item.original)) {
                restored = false;
            }
        }
    }
    return restored;
}

void PauseClockHooks() {
    active.store(false, std::memory_order_release);
    menuHookArmed.store(true, std::memory_order_release);
    if (RestoreInstalledSlots()) {
        installedSlotCount = 0;
        hookedModuleCount = 0;
        activeBackend.store(backendNone, std::memory_order_release);
        InterlockedExchange(&status->backend, backendNone);
        InterlockedExchange(&status->state, stopped);
        RefreshAllTaskbars();
    }
}

void StopClockHooks() {
    menuHookArmed.store(false, std::memory_order_release);
    shiftRightDown.store(false, std::memory_order_release);
    active.store(false, std::memory_order_release);
    if (RestoreInstalledSlots()) {
        installedSlotCount = 0;
        hookedModuleCount = 0;
        activeBackend.store(backendNone, std::memory_order_release);
        InterlockedExchange(&status->backend, backendNone);
        InterlockedExchange(&status->state, stopped);
        RefreshAllTaskbars();
        if (status) {
            UnmapViewOfFile(status);
            status = nullptr;
        }
        if (statusMapping) {
            CloseHandle(statusMapping);
            statusMapping = nullptr;
        }
    }
}

}  // namespace

extern "C" __declspec(dllexport) DWORD WINAPI ClockControl(LPVOID) {
    AcquireSRWLockExclusive(&controlLock);
    if (!status) {
        statusMapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, statusMappingName);
        if (statusMapping) {
            status = static_cast<ClockStatus*>(
                MapViewOfFile(statusMapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ClockStatus)));
            if (!status) {
                DWORD error = GetLastError();
                CloseHandle(statusMapping);
                statusMapping = nullptr;
                SetLastError(error);
            }
        }
    }
    if (!status) {
        DWORD error = GetLastError();
        ReleaseSRWLockExclusive(&controlLock);
        return error ? error : ERROR_INVALID_HANDLE;
    }

    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    DWORD owner = 0;
    if (taskbar) GetWindowThreadProcessId(taskbar, &owner);
    if (!taskbar || owner != GetCurrentProcessId()) {
        RecordError(ERROR_INVALID_WINDOW_HANDLE);
    } else {
        if (status->desired == startClock) StartClock(taskbar);
        else if (status->desired == refreshClock) RefreshAllTaskbars();
        else if (status->desired == pauseClock) PauseClockHooks();
        else if (status->desired == stopClock) StopClockHooks();
    }

    DWORD result = (status && status->state == failed) ? static_cast<DWORD>(status->error) : 0;
    ReleaseSRWLockExclusive(&controlLock);
    return result;
}

// Installed from the persistent runner process via SetWindowsHookExW(WH_MOUSE, ..., taskbarThread)
// so the hook handle stays alive for the lifetime of the runner instead of a transient remote thread.
extern "C" __declspec(dllexport) LRESULT CALLBACK ClockMouseHook(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && menuHookArmed.load(std::memory_order_acquire)) {
        bool isDown = (wParam == WM_RBUTTONDOWN || wParam == WM_NCRBUTTONDOWN);
        bool isUp = (wParam == WM_RBUTTONUP || wParam == WM_NCRBUTTONUP);
        if (isDown || isUp) {
            bool shiftHeld = ((GetKeyState(VK_SHIFT) | GetAsyncKeyState(VK_SHIFT)) & 0x8000) != 0;
            const auto* info = reinterpret_cast<const MOUSEHOOKSTRUCT*>(lParam);
            if (isDown) {
                if (shiftHeld && info && IsClockHit(info->hwnd, info->pt)) {
                    shiftRightDown.store(true, std::memory_order_release);
                    return 1;
                }
                shiftRightDown.store(false, std::memory_order_release);
            } else {
                bool wasArmedDown = shiftRightDown.exchange(false, std::memory_order_acq_rel);
                if (wasArmedDown || (shiftHeld && info && IsClockHit(info->hwnd, info->pt))) {
                    if (status) {
                        POINT pt{};
                        if (info) pt = info->pt;
                        else GetCursorPos(&pt);
                        InterlockedExchange(&status->menuX, pt.x);
                        InterlockedExchange(&status->menuY, pt.y);
                        if (status->runnerPid) AllowSetForegroundWindow(status->runnerPid);
                    }
                    if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, menuEventName)) {
                        SetEvent(ev);
                        CloseHandle(ev);
                    }
                    // Swallow Shift+Right-Click so the native taskbar menu does not appear simultaneously.
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}
