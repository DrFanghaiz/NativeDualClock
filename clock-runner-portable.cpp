// Portable single-file build (v2.1):
// - Dynamically hooks both Windows 10/11 Native Taskbars and StartAllBack 3.x builds.
// - Supports Shift + Right-Click context menu directly on the taskbar clock.
// - Automatically attaches to parent terminal for CLI commands (--status/--diagnose/--help).
// - Cleanly stops legacy v1.1/v1.2/v2.0 instances during live upgrade without restarting Explorer.
#include "clock-protocol.hpp"
#include "clock-loader.hpp"
#include "clock-profiles.hpp"
#include <commctrl.h>
#include <algorithm>
#include <span>
#include <winver.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace {

constexpr wchar_t productTitle[] = L"双时区时钟 NativeDualClock";
constexpr wchar_t portableVersion[] = L"2.2.2-portable";
constexpr wchar_t hookFileName[] = L"NativeDualClockHook-2.2.2.dll";
constexpr wchar_t cacheRoot[] = L"NativeDualClock";
constexpr int hookResourceId = 101;
constexpr wchar_t autostartName[] = L"NativeDualClockPortable";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

enum class HookState { missing, present, stale };

void EnableDarkModeMenus() {
    HMODULE uxtheme = GetModuleHandleW(L"uxtheme.dll");
    if (!uxtheme) uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!uxtheme) return;
    using SetPreferredAppModeFn = int (WINAPI*)(int);
    using FlushMenuThemesFn = void (WINAPI*)();
    if (auto setMode = reinterpret_cast<SetPreferredAppModeFn>(
            GetProcAddress(uxtheme, MAKEINTRESOURCEA(135)))) {
        setMode(1);
    }
    if (auto flush = reinterpret_cast<FlushMenuThemesFn>(
            GetProcAddress(uxtheme, MAKEINTRESOURCEA(136)))) {
        flush();
    }
}

std::wstring ExecutablePath() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

void CleanupAdjacentTempExe() {
    std::wstring dir = ExecutablePath();
    size_t slash = dir.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return;
    std::wstring leftover = dir.substr(0, slash + 1) + L"NativeDualClockPortable-old.tmp.exe";
    DeleteFileW(leftover.c_str());
}

struct ConsoleSession {
    bool attachedConsole = false;
    bool hasStreamOutput = false;
    UINT previousOutCp = 0;

    void AttachIfNeeded() {
        HANDLE stdOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if (stdOut && stdOut != INVALID_HANDLE_VALUE) {
            DWORD type = GetFileType(stdOut);
            if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE || type == FILE_TYPE_CHAR) {
                hasStreamOutput = true;
                return;
            }
        }
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            attachedConsole = true;
            previousOutCp = GetConsoleOutputCP();
            SetConsoleOutputCP(CP_UTF8);
            FILE* out = nullptr;
            FILE* err = nullptr;
            freopen_s(&out, "CONOUT$", "w", stdout);
            freopen_s(&err, "CONOUT$", "w", stderr);
            hasStreamOutput = (out != nullptr);
            if (hasStreamOutput) std::printf("\n");
        }
    }

    ~ConsoleSession() {
        if (hasStreamOutput) {
            std::fflush(stdout);
            std::fflush(stderr);
        }
        if (attachedConsole) {
            if (previousOutCp != 0) SetConsoleOutputCP(previousOutCp);
            FreeConsole();
        }
    }
};

std::string WideToUtf8(PCWSTR text) {
    if (!text || !*text) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), needed);
    return out;
}

const char* BackendLabelUtf8(LONG backend) {
    switch (backend) {
        case backendStartAllBack: return "startallback";
        case backendWin11Native: return "win11-native";
        case backendWin10Native: return "win10-native";
        default: return "none";
    }
}

PCWSTR BackendDisplayName(LONG backend) {
    switch (backend) {
        case backendStartAllBack: return L"StartAllBack 任务栏动态引擎";
        case backendWin11Native: return L"Windows 11 原生 XAML 任务栏引擎";
        case backendWin10Native: return L"Windows 10 原生任务栏引擎";
        default: return L"等待挂载";
    }
}

bool TraceEnabled() {
    wchar_t buffer[16]{};
    DWORD length = GetEnvironmentVariableW(L"NDC_TRACE", buffer, ARRAYSIZE(buffer));
    return length > 0 && buffer[0] != L'0';
}

void Trace(const wchar_t* format, ...) {
    if (!TraceEnabled()) return;
    wchar_t message[1024]{};
    va_list arguments;
    va_start(arguments, format);
    std::vswprintf(message, ARRAYSIZE(message), format, arguments);
    va_end(arguments);
    std::string utf8 = WideToUtf8(message);
    std::fprintf(stderr, "[trace] %s\n", utf8.c_str());
}

bool MakeDirectories(const std::wstring& path) {
    if (path.empty()) return false;
    size_t start = 0;
    if (path.size() >= 2 && path[1] == L':') start = 2;
    while (start <= path.size()) {
        size_t slash = path.find(L'\\', start);
        std::wstring part = path.substr(0, slash == std::wstring::npos ? path.size() : slash);
        if (part.size() > start) {
            if (!CreateDirectoryW(part.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
                return false;
            }
        }
        if (slash == std::wstring::npos) break;
        start = slash + 1;
    }
    return true;
}

bool BaseDirectory(std::wstring& root) {
    for (PCWSTR name : {L"NDC_CACHE_DIR", L"LOCALAPPDATA", L"APPDATA"}) {
        DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
        if (size <= 1) continue;
        root.resize(size);
        DWORD length = GetEnvironmentVariableW(name, root.data(), size);
        if (!length || length >= size) return false;
        root.resize(length);
        root += L"\\";
        root += cacheRoot;
        return true;
    }
    return false;
}

void Log(const wchar_t* format, ...) {
    std::wstring root;
    if (!BaseDirectory(root)) return;
    MakeDirectories(root);
    std::wstring path = root + L"\\runner.log";
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes) &&
        (attributes.nFileSizeLow > 262144ull || attributes.nFileSizeHigh)) {
        std::wstring archive = root + L"\\runner.old.log";
        MoveFileExW(path.c_str(), archive.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t message[1024]{};
    va_list arguments;
    va_start(arguments, format);
    std::vswprintf(message, ARRAYSIZE(message), format, arguments);
    va_end(arguments);
    wchar_t line[1200]{};
    std::swprintf(line, ARRAYSIZE(line), L"%04u-%02u-%02u %02u:%02u:%02u pid=%lu %ls\r\n",
                  now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
                  GetCurrentProcessId(), message);
    std::string utf8 = WideToUtf8(line);
    if (utf8.empty()) return;
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    CloseHandle(file);
}

bool CachePath(std::span<const BYTE> bytes, std::wstring& path) {
    unsigned long long hash = 1469598103934665603ull;
    for (BYTE byte : bytes) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    wchar_t tag[24]{};
    std::swprintf(tag, ARRAYSIZE(tag), L"hook-%016llx", hash);
    std::wstring root;
    if (!BaseDirectory(root)) return false;
    path = root + L"\\" + tag;
    return true;
}

void PruneStaleCaches(const std::wstring& keep) {
    size_t slash = keep.find_last_of(L'\\');
    if (slash == std::wstring::npos) return;
    std::wstring parent = keep.substr(0, slash);
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW((parent + L"\\hook-*").c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) return;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        std::wstring other = parent + L"\\" + data.cFileName;
        if (_wcsicmp(other.c_str(), keep.c_str()) == 0) continue;
        WIN32_FIND_DATAW inner{};
        HANDLE innerSearch = FindFirstFileW((other + L"\\*.dll").c_str(), &inner);
        if (innerSearch != INVALID_HANDLE_VALUE) {
            do {
                DeleteFileW((other + L"\\" + inner.cFileName).c_str());
            } while (FindNextFileW(innerSearch, &inner));
            FindClose(innerSearch);
        }
        RemoveDirectoryW(other.c_str());
    } while (FindNextFileW(search, &data));
    FindClose(search);
}

bool ReadHookResource(std::span<const BYTE>& bytes) {
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(hookResourceId), RT_RCDATA);
    if (!resource) return false;
    DWORD size = SizeofResource(nullptr, resource);
    HGLOBAL loaded = size ? LoadResource(nullptr, resource) : nullptr;
    if (!loaded) return false;
    const auto* data = static_cast<const BYTE*>(LockResource(loaded));
    if (!data) return false;
    bytes = {data, size};
    return true;
}

bool FileMatches(PCWSTR path, std::span<const BYTE> expected) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool matches = GetFileSizeEx(file, &size) && size.QuadPart == static_cast<LONGLONG>(expected.size());
    BYTE buffer[16384];
    while (matches && !expected.empty()) {
        DWORD count = static_cast<DWORD>((std::min)(expected.size(), sizeof(buffer)));
        DWORD read = 0;
        matches = ReadFile(file, buffer, count, &read, nullptr) && read == count &&
                  std::memcmp(buffer, expected.data(), count) == 0;
        expected = expected.subspan(count);
    }
    CloseHandle(file);
    return matches;
}

bool WriteAll(PCWSTR path, std::span<const BYTE> bytes) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
              written == bytes.size() && FlushFileBuffers(file);
    if (!ok) SetLastError(GetLastError() ? GetLastError() : ERROR_WRITE_FAULT);
    CloseHandle(file);
    return ok;
}

bool EnsureHookDll(std::wstring& path, HookState& state, DWORD& error) {
    std::span<const BYTE> bytes;
    if (!ReadHookResource(bytes)) {
        error = ERROR_RESOURCE_NOT_FOUND;
        Trace(L"resource missing");
        return false;
    }
    std::wstring directory;
    if (!CachePath(bytes, directory)) {
        error = ERROR_ENVVAR_NOT_FOUND;
        Trace(L"no LOCALAPPDATA");
        return false;
    }
    if (!MakeDirectories(directory)) {
        error = GetLastError();
        Trace(L"mkdir %ls failed: %lu", directory.c_str(), error);
        return false;
    }
    path = directory + L"\\" + hookFileName;
    Trace(L"cache=%ls", path.c_str());
    if (FileMatches(path.c_str(), bytes)) {
        state = HookState::present;
        error = 0;
        PruneStaleCaches(directory);
        return true;
    }
    state = HookState::missing;
    std::wstring temp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    if (!WriteAll(temp.c_str(), bytes)) {
        error = GetLastError();
        DeleteFileW(temp.c_str());
        return false;
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD moveError = GetLastError();
        DeleteFileW(temp.c_str());
        if (FileMatches(path.c_str(), bytes)) {
            state = HookState::present;
            error = 0;
            return true;
        }
        state = GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES ? HookState::missing : HookState::stale;
        error = moveError;
        return false;
    }
    state = HookState::present;
    error = 0;
    PruneStaleCaches(directory);
    return true;
}

void ReportFailure(DWORD error, bool quiet) {
    if (quiet) return;
    const wchar_t* reason = L"未能将双时区时钟挂钩装入 Explorer。";
    switch (error) {
        case ERROR_MOD_NOT_FOUND:
            reason = L"Explorer 中未找到受支持的任务栏时钟模块（Windows 原生 SystemTray.dll / Taskbar.View.dll 或 StartAllBackX64.dll）。\n可运行 --diagnose 查看模块诊断详情。";
            break;
        case ERROR_BUSY:
            reason = L"任务栏时钟已被另一份挂钩程序占用。\n请先运行 --stop；若仍提示占用，重启资源管理器或注销重新登录即可释放。";
            break;
        case ERROR_ALREADY_INITIALIZED:
            reason = L"Explorer 中残留了无法跨权限接管的旧状态块。\n请重启资源管理器或注销后重新运行。";
            break;
        case ERROR_ACCESS_DENIED:
            reason = L"访问被拒绝：需要写入 %LOCALAPPDATA%\\NativeDualClock 并访问当前用户的 Explorer 进程。\n请在正常桌面会话中运行。";
            break;
        case ERROR_RESOURCE_NOT_FOUND:
            reason = L"程序内未找到内置的挂钩 DLL 资源，可执行文件可能已损坏。";
            break;
        default:
            break;
    }
    wchar_t message[1024]{};
    std::swprintf(message, ARRAYSIZE(message), L"%ls\n\n错误码：%lu", reason, error);
    MessageBoxW(nullptr, message, productTitle, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
}

void PresentCommandOutput(const ConsoleSession& console, const std::string& utf8Text, UINT icon = MB_ICONINFORMATION) {
    if (console.hasStreamOutput) {
        std::fwrite(utf8Text.data(), 1, utf8Text.size(), stdout);
    } else {
        std::wstring wide = Utf8ToWide(utf8Text);
        MessageBoxW(nullptr, wide.c_str(), productTitle, MB_OK | icon | MB_SETFOREGROUND);
    }
}

std::wstring AutostartCommand() {
    auto exe = ExecutablePath();
    if (exe.empty()) return {};
    return L"\"" + exe + L"\" --quiet";
}

bool ReadAutostart(std::wstring& value) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, runKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return false;
    wchar_t buffer[4096]{};
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    LSTATUS status = RegQueryValueExW(key, autostartName, nullptr, &type,
                                      reinterpret_cast<BYTE*>(buffer), &size);
    RegCloseKey(key);
    if (status != ERROR_SUCCESS || type != REG_SZ || size == 0) return false;
    value.assign(buffer, size / sizeof(wchar_t));
    while (!value.empty() && value.back() == L'\0') value.pop_back();
    return true;
}

bool WriteAutostart(const std::wstring& value) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, runKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) {
        SetLastError(status);
        return false;
    }
    status = RegSetValueExW(key, autostartName, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(value.c_str()),
                            static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (status != ERROR_SUCCESS) {
        SetLastError(status);
        return false;
    }
    return true;
}

bool InstallAutostart() {
    std::wstring value = AutostartCommand();
    return !value.empty() && WriteAutostart(value);
}

// Refresh autostart path automatically if the user already enabled autostart earlier,
// without forcing registry changes on casual portable test runs.
void RefreshExistingAutostartIfPresent() {
    std::wstring existing;
    if (!ReadAutostart(existing)) return;
    std::wstring desired = AutostartCommand();
    if (!desired.empty() && existing != desired) {
        WriteAutostart(desired);
    }
}

bool UninstallAutostart() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, runKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return true;
    LSTATUS status = RegDeleteValueW(key, autostartName);
    RegCloseKey(key);
    return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
}

template <typename LegacyStatus>
bool StopSingleLegacyInstance(PCWSTR stopName, PCWSTR mappingName) {
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, stopName);
    if (!event) return false;
    DWORD runnerPid = 0;
    if (HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, mappingName)) {
        if (const auto* legacy = static_cast<const LegacyStatus*>(
                MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(LegacyStatus)))) {
            runnerPid = legacy->runnerPid;
            UnmapViewOfFile(legacy);
        }
        CloseHandle(mapping);
    }
    HANDLE runner = runnerPid ? OpenProcess(SYNCHRONIZE, FALSE, runnerPid) : nullptr;
    SetEvent(event);
    CloseHandle(event);
    if (runner) {
        WaitForSingleObject(runner, 5000);
        CloseHandle(runner);
    }
    Log(L"stopped-legacy event=%ls pid=%lu", stopName, runnerPid);
    return true;
}

bool StopLegacyRunners() {
    bool v4 = StopSingleLegacyInstance<ClockStatus>(legacyStopEventPortableV4, legacyStatusMappingPortableV4);
    bool v3 = StopSingleLegacyInstance<ClockStatus>(legacyStopEventPortableV3, legacyStatusMappingPortableV3);
    bool v2 = StopSingleLegacyInstance<LegacyClockStatusV2>(legacyStopEventPortableV2, legacyStatusMappingPortableV2);
    bool v1p = StopSingleLegacyInstance<LegacyClockStatusV1>(legacyStopEventPortableV1, legacyStatusMappingPortableV1);
    bool v1i = StopSingleLegacyInstance<LegacyClockStatusV1>(legacyStopEventInstalledV1, legacyStatusMappingInstalledV1);
    return v4 || v3 || v2 || v1p || v1i;
}

int PrintStatus(const ConsoleSession& console) {
    std::span<const BYTE> bytes;
    std::wstring directory, path;
    HookState state = HookState::missing;
    if (ReadHookResource(bytes) && CachePath(bytes, directory)) {
        path = directory + L"\\" + hookFileName;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) state = HookState::missing;
        else state = FileMatches(path.c_str(), bytes) ? HookState::present : HookState::stale;
    }
    const char* hookText = state == HookState::present ? "present" : state == HookState::stale ? "stale" : "missing";
    std::wstring autoVal;
    bool autostartOn = ReadAutostart(autoVal);

    char out[2048]{};
    // Explorer can keep the mapping alive after the runner has disappeared.
    HANDLE runner = OpenMutexW(SYNCHRONIZE, FALSE, runnerMutexName);
    if (!runner && GetLastError() != ERROR_FILE_NOT_FOUND) return static_cast<int>(GetLastError());
    HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, statusMappingName);
    if (runner) CloseHandle(runner);
    if (mapping && !runner) {
        CloseHandle(mapping);
        PresentCommandOutput(console, "state=orphaned\nrunnerPid=0\n", MB_ICONWARNING);
        return ERROR_NOT_FOUND;
    }
    if (!mapping) {
        std::snprintf(out, sizeof(out),
                      "state=not-running\nversion=%s\nautostart=%s\nhookDll=%s\nhookDllState=%s\n",
                      WideToUtf8(portableVersion).c_str(),
                      autostartOn ? "enabled" : "disabled",
                      WideToUtf8(path.c_str()).c_str(),
                      hookText);
        PresentCommandOutput(console, out);
        return ERROR_NOT_FOUND;
    }
    const auto* data = static_cast<const ClockStatus*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(ClockStatus)));
    if (!data) {
        DWORD error = GetLastError();
        CloseHandle(mapping);
        return static_cast<int>(error);
    }

    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    HWND tray = taskbar ? FindWindowExW(taskbar, nullptr, L"TrayNotifyWnd", nullptr) : nullptr;
    HWND clock = tray ? FindWindowExW(tray, nullptr, L"TrayClockWClass", nullptr) : nullptr;
    RECT bounds{};
    bool hasBounds = clock && GetWindowRect(clock, &bounds);

    std::string topUtf8 = WideToUtf8(data->firstTopText);
    std::string bottomUtf8 = WideToUtf8(data->firstBottomText);
    std::string modUtf8 = WideToUtf8(data->moduleName);

    int written = std::snprintf(
        out, sizeof(out),
        "state=%ld\nerror=%ld\nobserved=%ld\nbackend=%s\nmodule=%s\nmonitors=%ld\n"
        "explorerPid=%lu\nrunnerPid=%lu\nfirstTopText=%s\nfirstBottomText=%s\n",
        data->state, data->error, data->observed, BackendLabelUtf8(data->backend),
        modUtf8.c_str(), data->monitorCount, data->explorerPid, data->runnerPid,
        topUtf8.c_str(), bottomUtf8.c_str());

    if (hasBounds && written > 0 && static_cast<size_t>(written) < sizeof(out)) {
        written += std::snprintf(out + written, sizeof(out) - static_cast<size_t>(written),
                                 "clockWidth=%ld\nclockHeight=%ld\n",
                                 bounds.right - bounds.left, bounds.bottom - bounds.top);
    }
    if (written > 0 && static_cast<size_t>(written) < sizeof(out)) {
        std::snprintf(out + written, sizeof(out) - static_cast<size_t>(written),
                      "autostart=%s\nversion=%s\nhookDll=%s\nhookDllState=%s\n",
                      autostartOn ? "enabled" : "disabled",
                      WideToUtf8(portableVersion).c_str(),
                      WideToUtf8(path.c_str()).c_str(),
                      hookText);
    }

    UnmapViewOfFile(data);
    CloseHandle(mapping);
    PresentCommandOutput(console, out);
    return 0;
}

std::wstring QueryFileVersionText(const std::wstring& path) {
    DWORD handle = 0;
    DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (!size) return L"unknown";
    std::vector<BYTE> info(size);
    VS_FIXEDFILEINFO* fixed = nullptr;
    UINT fixedSize = 0;
    if (GetFileVersionInfoW(path.c_str(), 0, size, info.data()) &&
        VerQueryValueW(info.data(), L"\\", reinterpret_cast<void**>(&fixed), &fixedSize) &&
        fixed && fixedSize >= sizeof(VS_FIXEDFILEINFO)) {
        wchar_t text[64]{};
        std::swprintf(text, ARRAYSIZE(text), L"%lu.%lu.%lu.%lu",
                      HIWORD(fixed->dwFileVersionMS), LOWORD(fixed->dwFileVersionMS),
                      HIWORD(fixed->dwFileVersionLS), LOWORD(fixed->dwFileVersionLS));
        return text;
    }
    return L"unknown";
}

bool InspectModuleOnDisk(const std::wstring& path, bool requireGlow, std::string& report) {
    char line[512]{};
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        std::snprintf(line, sizeof(line), "module=%s\n  status=not-found\n", WideToUtf8(path.c_str()).c_str());
        report += line;
        return false;
    }
    LARGE_INTEGER size{};
    HANDLE mapping = nullptr;
    const BYTE* view = nullptr;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0) {
        mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    }
    if (mapping) view = static_cast<const BYTE*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    if (!view) {
        if (mapping) CloseHandle(mapping);
        CloseHandle(file);
        std::snprintf(line, sizeof(line), "module=%s\n  status=map-failed\n", WideToUtf8(path.c_str()).c_str());
        report += line;
        return false;
    }

    ClockImportSlots slots{};
    bool resolved = ResolveFileImports(view, static_cast<size_t>(size.QuadPart), slots);
    bool compatible = requireGlow ? slots.HasStartAllBackSet() : resolved;
    std::wstring version = QueryFileVersionText(path);

    std::snprintf(
        line, sizeof(line),
        "module=%s\n  fileVersion=%s\n  timeDateStamp=0x%08lx sizeOfImage=0x%08zx\n"
        "  timeSlot=0x%zx dateSlot=0x%zx drawSlot=0x%zx\n  profile=%s\n",
        WideToUtf8(path.c_str()).c_str(),
        WideToUtf8(version.c_str()).c_str(),
        slots.timeDateStamp, slots.imageSize,
        slots.timeSlotRva, slots.dateSlotRva, slots.drawSlotRva,
        compatible ? "supported (dynamic-iat)" : "unsupported");
    report += line;

    UnmapViewOfFile(view);
    CloseHandle(mapping);
    CloseHandle(file);
    return compatible;
}

int Diagnose(const ConsoleSession& console) {
    wchar_t progFiles[MAX_PATH]{};
    wchar_t winDir[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"ProgramW6432", progFiles, ARRAYSIZE(progFiles))) {
        GetEnvironmentVariableW(L"ProgramFiles", progFiles, ARRAYSIZE(progFiles));
    }
    GetWindowsDirectoryW(winDir, ARRAYSIZE(winDir));

    std::string report;
    bool anySupported = false;

    if (progFiles[0]) {
        std::wstring sab = std::wstring(progFiles) + L"\\StartAllBack\\StartAllBackX64.dll";
        if (InspectModuleOnDisk(sab, true, report)) anySupported = true;
    }
    if (winDir[0]) {
        const std::wstring candidates[] = {
            std::wstring(winDir) + L"\\SystemApps\\MicrosoftWindows.Client.Core_cw5n1h2txyewy\\SystemTray.dll",
            std::wstring(winDir) + L"\\SystemApps\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\Taskbar.View.dll",
            std::wstring(winDir) + L"\\SystemApps\\MicrosoftWindows.Client.Core_cw5n1h2txyewy\\Taskbar.View.dll",
            std::wstring(winDir) + L"\\System32\\taskbar.dll",
        };
        for (const auto& candidate : candidates) {
            if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
                if (InspectModuleOnDisk(candidate, false, report)) anySupported = true;
            }
        }
    }
    report += anySupported ? "overall=ready\n" : "overall=no-compatible-module\n";
    PresentCommandOutput(console, report, anySupported ? MB_ICONINFORMATION : MB_ICONWARNING);
    return anySupported ? 0 : static_cast<int>(ERROR_MOD_NOT_FOUND);
}

int PrintHelp(const ConsoleSession& console) {
    char out[2048]{};
    std::snprintf(
        out, sizeof(out),
        "双时区时钟 NativeDualClock %s（便携单文件版）\n\n"
        "显示效果：\n"
        "  上行  美东/本地 HH:mm │ MM/DD\n"
        "  下行  北京      HH:mm │ MM/DD\n"
        "  （若系统时区本身为北京时间，上行自动切换为美东时间；悬停提示同步显示双时区完整年月日星期）\n\n"
        "支持环境：\n"
        "  - Windows 11 原生任务栏（SystemTray.dll / Taskbar.View.dll 动态导入表挂钩）\n"
        "  - StartAllBack 3.x x64 各版本（StartAllBackX64.dll 动态导入表与三列像素对齐绘制）\n"
        "  - Windows 10 原生任务栏及多显示器副任务栏\n\n"
        "快捷操作：\n"
        "  - Shift + 右键点击任务栏时钟：直接弹出快捷控制菜单（普通右键保留系统原菜单）\n"
        "  - 运行中再次双击本程序：打开详细状态与控制面板\n\n"
        "命令参数：\n"
        "  （无参数）            未运行时静默启动；已运行时打开图形状态与控制面板\n"
        "  --status              输出当前运行状态与挂钩后端详情\n"
        "  --stop                停止双时区并恢复系统单时区\n"
        "  --diagnose            诊断本机原任务栏及 StartAllBack 动态挂钩兼容性\n"
        "  --autostart           启动并同时写入当前用户开机自启\n"
        "  --no-autostart        本次启动不改动开机自启\n"
        "  --install-autostart   仅写入当前用户登录自启\n"
        "  --uninstall-autostart 取消当前用户登录自启\n"
        "  --quiet               静默模式，不弹提示窗（供登录自启调用）\n"
        "  --version / --help    查看版本与帮助\n",
        WideToUtf8(portableVersion).c_str());
    PresentCommandOutput(console, out);
    return 0;
}

int StopRunner(const ConsoleSession& console, bool silentUi = false) {
    bool stoppedLegacy = StopLegacyRunners();
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, stopEventName);
    if (!event) {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND) {
            if (!silentUi) PresentCommandOutput(console, "stop=denied\n", MB_ICONWARNING);
            return static_cast<int>(error);
        }
        if (!silentUi) {
            PresentCommandOutput(console, stoppedLegacy ? "stop=signaled-legacy\n" : "stop=already-stopped\n");
        }
        return 0;
    }
    HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, statusMappingName);
    if (!mapping) {
        CloseHandle(event);
        if (!silentUi) PresentCommandOutput(console, "stop=already-stopped\n");
        return 0;
    }
    const auto* data = static_cast<const ClockStatus*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(ClockStatus)));
    if (!data) {
        DWORD error = GetLastError();
        CloseHandle(mapping);
        CloseHandle(event);
        return static_cast<int>(error);
    }
    DWORD runnerPid = data->runnerPid;
    Log(L"stop-requested target=%lu", runnerPid);
    UnmapViewOfFile(data);
    CloseHandle(mapping);
    if (runnerPid == GetCurrentProcessId()) {
        SetEvent(event);
        CloseHandle(event);
        return 0;
    }

    HANDLE runner = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, runnerPid);
    if (!runner) {
        CloseHandle(event);
        if (!silentUi) PresentCommandOutput(console, "stop=orphaned\n", MB_ICONWARNING);
        return static_cast<int>(ERROR_NOT_FOUND);
    }
    bool signaled = SetEvent(event) != 0;
    DWORD signalError = signaled ? 0 : GetLastError();
    CloseHandle(event);
    if (!signaled) {
        CloseHandle(runner);
        return static_cast<int>(signalError);
    }
    DWORD wait = WaitForSingleObject(runner, 10000);
    if (wait != WAIT_OBJECT_0) {
        CloseHandle(runner);
        if (!silentUi) PresentCommandOutput(console, "stop=timeout\n", MB_ICONWARNING);
        return static_cast<int>(wait == WAIT_FAILED ? GetLastError() : ERROR_TIMEOUT);
    }
    DWORD exitCode = 0;
    GetExitCodeProcess(runner, &exitCode);
    CloseHandle(runner);
    if (!silentUi) {
        char msg[64]{};
        std::snprintf(msg, sizeof(msg), "stop=signaled exit=%lu\n", exitCode);
        PresentCommandOutput(console, msg);
    }
    return static_cast<int>(exitCode);
}

void ShowInteractiveControlDialog(const ConsoleSession& console, bool* outStopRequested = nullptr) {
    EnableDarkModeMenus();
    LONG backend = backendNone;
    LONG monitors = 0;
    wchar_t modName[64]{};
    wchar_t topSample[64]{};
    wchar_t bottomSample[64]{};

    if (HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, statusMappingName)) {
        if (const auto* data = static_cast<const ClockStatus*>(
                MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(ClockStatus)))) {
            backend = data->backend;
            monitors = data->monitorCount;
            wcsncpy_s(modName, data->moduleName, _TRUNCATE);
            wcsncpy_s(topSample, data->firstTopText, _TRUNCATE);
            wcsncpy_s(bottomSample, data->firstBottomText, _TRUNCATE);
            UnmapViewOfFile(data);
        }
        CloseHandle(mapping);
    }

    std::wstring autoValue;
    bool autostartOn = ReadAutostart(autoValue);

    wchar_t summary[768]{};
    std::swprintf(
        summary, ARRAYSIZE(summary),
        L"当前引擎：%ls%ls%ls%ls\n"
        L"受控任务栏：%ld 个显示器\n"
        L"开机自启：%ls\n"
        L"%ls%ls%ls%ls",
        BackendDisplayName(backend),
        modName[0] ? L" (" : L"", modName, modName[0] ? L")" : L"",
        monitors > 0 ? monitors : 1,
        autostartOn ? L"已开启" : L"未开启",
        topSample[0] ? L"\n当前样式预览：\n  " : L"",
        topSample,
        bottomSample[0] ? L"\n  " : L"",
        bottomSample);

    using TaskDialogIndirectFn = HRESULT (WINAPI*)(const TASKDIALOGCONFIG*, int*, int*, BOOL*);
    HMODULE comctl = LoadLibraryW(L"comctl32.dll");
    auto taskDialog = comctl ? reinterpret_cast<TaskDialogIndirectFn>(
                                   GetProcAddress(comctl, "TaskDialogIndirect"))
                             : nullptr;

    constexpr int idStop = 1001;
    constexpr int idToggleAuto = 1002;
    constexpr int idKeepRunning = 1003;

    int chosen = idKeepRunning;
    if (taskDialog) {
        const wchar_t* toggleText = autostartOn
            ? L"取消开机自动启动\n从当前用户的 Windows 登录启动项中移除"
            : L"开启开机自动启动\n登录 Windows 时自动在后台启动双时区时钟";

        const TASKDIALOG_BUTTON buttons[] = {
            {idStop, L"停止双时区时钟\n立即卸载挂钩并恢复系统默认单时区显示"},
            {idToggleAuto, toggleText},
            {idKeepRunning, L"保持运行并关闭窗口\n不做任何修改"},
        };

        TASKDIALOGCONFIG config{};
        config.cbSize = sizeof(config);
        config.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION;
        config.pszWindowTitle = productTitle;
        config.hInstance = GetModuleHandleW(nullptr);
        config.pszMainIcon = MAKEINTRESOURCEW(1);
        config.pszMainInstruction = L"双时区时钟正在后台运行";
        config.pszContent = summary;
        config.pButtons = buttons;
        config.cButtons = ARRAYSIZE(buttons);
        config.nDefaultButton = idKeepRunning;

        if (FAILED(taskDialog(&config, &chosen, nullptr, nullptr))) {
            chosen = idKeepRunning;
        }
    } else {
        std::wstring fallback = std::wstring(summary) + L"\n\n是否现在停止双时区时钟并恢复单时区？";
        if (MessageBoxW(nullptr, fallback.c_str(), productTitle,
                        MB_YESNO | MB_ICONINFORMATION | MB_SETFOREGROUND) == IDYES) {
            chosen = idStop;
        }
    }
    if (comctl) FreeLibrary(comctl);

    if (chosen == idStop) {
        if (outStopRequested) *outStopRequested = true;
        else StopRunner(console, true);
    } else if (chosen == idToggleAuto) {
        if (autostartOn) UninstallAutostart();
        else InstallAutostart();
    }
}

void TrimTrailingSpaces(wchar_t* text) {
    if (!text) return;
    size_t len = wcslen(text);
    while (len > 0 && text[len - 1] == L' ') {
        text[--len] = L'\0';
    }
}

void ShowClockContextMenu(const ConsoleSession& console,
                          ClockStatus* status,
                          HANDLE process,
                          BYTE* remoteControl,
                          bool& uncertain,
                          bool& clockPaused,
                          bool& quitting,
                          const wchar_t*& stopReason) {
    static bool classRegistered = false;
    static constexpr wchar_t menuClassName[] = L"NativeDualClockMenuHost";
    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!classRegistered) {
        EnableDarkModeMenus();
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = instance;
        wc.lpszClassName = menuClassName;
        if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            classRegistered = true;
        }
    }
    HWND menuWnd = CreateWindowExW(WS_EX_TOOLWINDOW, menuClassName, L"", WS_POPUP,
                                   0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!menuWnd) return;

    HMENU menu = CreatePopupMenu();
    if (!menu) {
        DestroyWindow(menuWnd);
        return;
    }

    LONG backend = status ? status->backend : backendNone;
    wchar_t topSample[64]{};
    wchar_t bottomSample[64]{};
    if (status) {
        wcsncpy_s(topSample, status->firstTopText, _TRUNCATE);
        wcsncpy_s(bottomSample, status->firstBottomText, _TRUNCATE);
        TrimTrailingSpaces(topSample);
        TrimTrailingSpaces(bottomSample);
    }

    std::wstring autoValue;
    bool autostartOn = ReadAutostart(autoValue);

    wchar_t header[160]{};
    std::swprintf(header, ARRAYSIZE(header), L"双时区时钟 2.2.2 (%ls)",
                  clockPaused ? L"已暂停，仅保留快捷菜单" : BackendDisplayName(backend));

    constexpr UINT idHeader = 1;
    constexpr UINT idPreview = 2;
    constexpr UINT idToggleClock = 100;
    constexpr UINT idAutostart = 101;
    constexpr UINT idRefresh = 102;
    constexpr UINT idStatusDialog = 103;
    constexpr UINT idStop = 104;

    AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, idHeader, header);
    if (!clockPaused && (topSample[0] || bottomSample[0])) {
        wchar_t preview[160]{};
        if (topSample[0] && bottomSample[0]) {
            std::swprintf(preview, ARRAYSIZE(preview), L"%ls  /  %ls", topSample, bottomSample);
        } else {
            std::swprintf(preview, ARRAYSIZE(preview), L"%ls", topSample[0] ? topSample : bottomSample);
        }
        AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, idPreview, preview);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (!clockPaused ? MF_CHECKED : MF_UNCHECKED), idToggleClock, L"启用双时区显示");
    AppendMenuW(menu, MF_STRING | (autostartOn ? MF_CHECKED : MF_UNCHECKED), idAutostart, L"开机自动启动");
    AppendMenuW(menu, MF_STRING | (clockPaused ? (MF_GRAYED | MF_DISABLED) : MF_ENABLED), idRefresh, L"刷新任务栏时钟");
    AppendMenuW(menu, MF_STRING, idStatusDialog, L"打开详细状态面板...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, idStop, L"彻底退出程序（恢复单时区）");

    POINT pt{status ? status->menuX : 0, status ? status->menuY : 0};
    if (pt.x == 0 && pt.y == 0) GetCursorPos(&pt);

    SetForegroundWindow(menuWnd);
    UINT cmd = static_cast<UINT>(TrackPopupMenuEx(
        menu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTALIGN | TPM_BOTTOMALIGN,
        pt.x, pt.y, menuWnd, nullptr));
    PostMessageW(menuWnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    DestroyWindow(menuWnd);

    if (cmd == idToggleClock) {
        if (status && !uncertain && process && remoteControl &&
            WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
            clockPaused = !clockPaused;
            DWORD result = 0;
            InterlockedExchange(&status->desired, clockPaused ? pauseClock : startClock);
            InvokeRemote(process, remoteControl, nullptr, result, uncertain);
            if (!clockPaused) InterlockedExchange(&status->desired, startClock);
        }
    } else if (cmd == idAutostart) {
        if (autostartOn) UninstallAutostart();
        else InstallAutostart();
    } else if (cmd == idRefresh) {
        if (!clockPaused && status && !uncertain && process && remoteControl &&
            WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
            DWORD result = 0;
            InterlockedExchange(&status->desired, refreshClock);
            InvokeRemote(process, remoteControl, nullptr, result, uncertain);
            InterlockedExchange(&status->desired, startClock);
        }
    } else if (cmd == idStatusDialog) {
        bool dialogStop = false;
        ShowInteractiveControlDialog(console, &dialogStop);
        if (dialogStop) {
            quitting = true;
            stopReason = L"dialog-stop";
        }
    } else if (cmd == idStop) {
        quitting = true;
        stopReason = L"menu-stop";
    }
}

int RunClock(const ConsoleSession& console, bool quiet) {
    StopLegacyRunners();
    // Only the lifetime of this named object matters. No ownership or full access is needed.
    HANDLE mutex = CreateMutexExW(nullptr, runnerMutexName, 0, SYNCHRONIZE);
    if (!mutex) {
        DWORD error = GetLastError();
        Trace(L"mutex failed: %lu", error);
        return static_cast<int>(error);
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        Trace(L"another runner is alive");
        Log(L"exit reason=already-running");
        CloseHandle(mutex);
        if (!quiet) ShowInteractiveControlDialog(console);
        return 0;
    }

    std::wstring libraryPath;
    HookState state = HookState::missing;
    DWORD cacheError = 0;
    if (!EnsureHookDll(libraryPath, state, cacheError)) {
        CloseHandle(mutex);
        ReportFailure(cacheError ? cacheError : ERROR_OPEN_FAILED, quiet);
        return cacheError ? static_cast<int>(cacheError) : ERROR_OPEN_FAILED;
    }

    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, stopEventName);
    if (!stop) {
        DWORD error = GetLastError();
        CloseHandle(mutex);
        return static_cast<int>(error);
    }

    HANDLE menuEvent = CreateEventW(nullptr, FALSE, FALSE, menuEventName);
    if (!menuEvent) {
        DWORD error = GetLastError();
        CloseHandle(stop);
        CloseHandle(mutex);
        return static_cast<int>(error);
    }

    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                        sizeof(ClockStatus), statusMappingName);
    if (!mapping) {
        DWORD error = GetLastError();
        CloseHandle(menuEvent);
        CloseHandle(stop);
        CloseHandle(mutex);
        if (error == ERROR_ACCESS_DENIED) {
            HANDLE leftover = OpenFileMappingW(FILE_MAP_READ, FALSE, statusMappingName);
            if (leftover) {
                CloseHandle(leftover);
                return ERROR_ALREADY_INITIALIZED;
            }
        }
        return static_cast<int>(error);
    }

    auto* status = static_cast<ClockStatus*>(
        MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ClockStatus)));
    if (!status) {
        DWORD error = GetLastError();
        CloseHandle(mapping);
        CloseHandle(menuEvent);
        CloseHandle(stop);
        CloseHandle(mutex);
        return static_cast<int>(error);
    }

    Log(L"start version=%ls hook=%ls", portableVersion, libraryPath.c_str());
    if (status->runnerPid && status->state == running)
        Log(L"recover previous-runner=%lu explorer=%lu", status->runnerPid, status->explorerPid);
    status->runnerPid = GetCurrentProcessId();
    InterlockedExchange(&status->desired, startClock);
    InterlockedExchange(&status->state, waiting);

    HMODULE library = LoadLibraryExW(libraryPath.c_str(), nullptr,
                                     LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) {
        DWORD error = GetLastError();
        UnmapViewOfFile(status);
        CloseHandle(mapping);
        CloseHandle(menuEvent);
        CloseHandle(stop);
        CloseHandle(mutex);
        return static_cast<int>(error);
    }
    auto* control = reinterpret_cast<BYTE*>(GetProcAddress(library, "ClockControl"));
    if (!control) {
        DWORD error = GetLastError();
        FreeLibrary(library);
        UnmapViewOfFile(status);
        CloseHandle(mapping);
        CloseHandle(menuEvent);
        CloseHandle(stop);
        CloseHandle(mutex);
        return static_cast<int>(error);
    }
    auto mouseHookProc = reinterpret_cast<HOOKPROC>(GetProcAddress(library, "ClockMouseHook"));
    size_t controlOffset = static_cast<size_t>(control - reinterpret_cast<BYTE*>(library));

    HANDLE process = nullptr;
    BYTE* remoteControl = nullptr;
    HHOOK mouseHook = nullptr;
    DWORD mouseHookThread = 0;
    DWORD attachedPid = 0;
    HRESULT restart = RegisterApplicationRestart(L"--quiet --no-autostart", RESTART_NO_PATCH | RESTART_NO_REBOOT);
    if (FAILED(restart)) Log(L"restart registration failed hr=0x%08lx", static_cast<DWORD>(restart));
    DWORD missingTaskbarTicks = 0;
    bool uncertain = false;
    bool clockPaused = false;
    int exitCode = 0;
    bool quitting = false;
    const wchar_t* stopReason = L"running";

    while (!quitting) {
        HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
        DWORD pid = 0;
        if (taskbar) GetWindowThreadProcessId(taskbar, &pid);

        if (pid) {
            missingTaskbarTicks = 0;
        } else if (missingTaskbarTicks < 15 && ++missingTaskbarTicks == 15) {
            Log(L"waiting for taskbar; retry every 10 seconds");
        }

        if (pid != attachedPid) {
            if (mouseHook) {
                UnhookWindowsHookEx(mouseHook);
                mouseHook = nullptr;
                mouseHookThread = 0;
            }
            if (process) {
                CloseHandle(process);
                process = nullptr;
            }
            remoteControl = nullptr;
            uncertain = false;
            clockPaused = false;
            attachedPid = pid;
            // Reconnecting to an already active hook does not reselect its backend.
            if (pid && status->explorerPid != pid) {
                status->moduleName[0] = L'\0';
                InterlockedExchange(&status->backend, backendNone);
            }
            if (pid) status->explorerPid = pid;
            status->firstTopText[0] = L'\0';
            status->firstBottomText[0] = L'\0';
            InterlockedExchange(&status->observed, 0);
            InterlockedExchange(&status->monitorCount, 0);
            InterlockedExchange(&status->error, 0);
            InterlockedExchange(&status->state, waiting);
            InterlockedExchange(&status->desired, startClock);
            if (pid) Log(L"attach explorer pid=%lu", pid);
        }

        if (pid && status->state == waiting && !clockPaused) {
            DWORD error = 0;
            if (!process) {
                process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                      PROCESS_VM_READ | PROCESS_VM_WRITE | SYNCHRONIZE, FALSE, pid);
                if (!process) error = GetLastError();
                if (process) {
                    std::wstring windows(MAX_PATH, L'\0');
                    UINT length = GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size()));
                    if (length >= windows.size()) {
                        windows.resize(length);
                        length = GetWindowsDirectoryW(windows.data(), length);
                    }
                    if (!length || length >= windows.size()) {
                        error = length ? ERROR_INSUFFICIENT_BUFFER : GetLastError();
                    } else {
                        windows.resize(length);
                        windows += L"\\explorer.exe";
                        DWORD count = static_cast<DWORD>(windows.size() + 1);
                        std::wstring image(count, L'\0');
                        if (!QueryFullProcessImageNameW(process, 0, image.data(), &count))
                            error = GetLastError();
                        else if (_wcsicmp(image.c_str(), windows.c_str()) != 0)
                            error = ERROR_BAD_EXE_FORMAT;
                    }
                }
            }
            if (!error && !remoteControl) {
                BYTE* module = LoadClockModule(process, pid, libraryPath.c_str(), uncertain);
                if (module) remoteControl = module + controlOffset;
                else error = GetLastError();
            }
            if (!error) {
                DWORD result = 0;
                if (!InvokeRemote(process, remoteControl, nullptr, result, uncertain)) error = GetLastError();
                else if (result) error = result;
            }
            // A shell restart can race the initial taskbar lookup.
            if (error && !uncertain && !IsWindow(taskbar)) {
                Log(L"taskbar disappeared during attach error=%lu", error);
                if (process) CloseHandle(process);
                process = nullptr;
                remoteControl = nullptr;
                attachedPid = 0;
                InterlockedExchange(&status->state, waiting);
            } else if (error) {
                InterlockedExchange(&status->error, static_cast<LONG>(error));
                InterlockedExchange(&status->state, failed);
                Log(L"failed error=%lu", error);
                ReportFailure(error, quiet);
                exitCode = static_cast<int>(error);
                stopReason = L"attach-failed";
                break;
            }
        }

        if (status->state == failed) {
            DWORD err = static_cast<DWORD>(status->error);
            Log(L"hook-failed error=%lu", err);
            ReportFailure(err, quiet);
            exitCode = static_cast<int>(err ? err : ERROR_GEN_FAILURE);
            stopReason = L"hook-failed";
            break;
        }

        if ((status->state == running || clockPaused) && taskbar && mouseHookProc) {
            DWORD taskbarThread = GetWindowThreadProcessId(taskbar, nullptr);
            if (taskbarThread && (!mouseHook || mouseHookThread != taskbarThread)) {
                if (mouseHook) {
                    UnhookWindowsHookEx(mouseHook);
                    mouseHook = nullptr;
                    mouseHookThread = 0;
                }
                mouseHook = SetWindowsHookExW(WH_MOUSE, mouseHookProc, library, taskbarThread);
                mouseHookThread = mouseHook ? taskbarThread : 0;
                Log(L"mouse-hook thread=%lu ok=%d err=%lu", taskbarThread, mouseHook != nullptr ? 1 : 0,
                    mouseHook ? 0ul : GetLastError());
            }
        }

        // Explorer exit signals its handle immediately. Occasionally recheck for a
        // taskbar rebuilt inside the same process, keeping fast retries during startup.
        HANDLE waitHandles[] = {stop, menuEvent, process};
        const DWORD count = process ? 3 : 2;
        const DWORD timeout = missingTaskbarTicks >= 15 ? 10000 :
                              mouseHook && (status->state == running || clockPaused) ? 60000 : 2000;
        DWORD wait = MsgWaitForMultipleObjects(count, waitHandles, FALSE, timeout, QS_ALLINPUT);
        if (wait == WAIT_OBJECT_0) {
            quitting = true;
            stopReason = L"stop-event";
        } else if (wait == WAIT_OBJECT_0 + 1) {
            ShowClockContextMenu(console, status, process, remoteControl, uncertain, clockPaused, quitting, stopReason);
        } else if (wait == WAIT_OBJECT_0 + count) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        } else if (wait == WAIT_FAILED) {
            exitCode = static_cast<int>(GetLastError());
            quitting = true;
            stopReason = L"wait-failed";
        }
    }

    if (mouseHook) {
        UnhookWindowsHookEx(mouseHook);
        mouseHook = nullptr;
        mouseHookThread = 0;
    }

    if (quitting) {
        InterlockedExchange(&status->desired, stopClock);
        if (uncertain) {
            exitCode = ERROR_IO_PENDING;
        } else if (process && remoteControl && WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
            DWORD result = 0;
            if (!InvokeRemote(process, remoteControl, nullptr, result, uncertain)) {
                exitCode = static_cast<int>(GetLastError());
            } else {
                exitCode = static_cast<int>(result);
            }
            if (status->state != stopped && !exitCode) {
                exitCode = status->error ? static_cast<int>(status->error) : ERROR_INVALID_STATE;
            }
        } else {
            InterlockedExchange(&status->state, stopped);
        }
    }

    if (process) CloseHandle(process);
    Log(L"exit reason=%ls exit=%d state=%ld backend=%ld error=%ld",
        stopReason, exitCode, status->state, status->backend, status->error);
    UnmapViewOfFile(status);
    CloseHandle(mapping);
    CloseHandle(menuEvent);
    CloseHandle(stop);
    FreeLibrary(library);
    CloseHandle(mutex);
    return exitCode;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    CleanupAdjacentTempExe();

    bool quiet = false;
    bool forceAutostart = false;
    bool skipAutostart = false;
    std::wstring action;
    bool badArgs = false;

    for (int i = 1; i < argc; ++i) {
        PCWSTR token = argv[i];
        if (_wcsicmp(token, L"--quiet") == 0) quiet = true;
        else if (_wcsicmp(token, L"--autostart") == 0) forceAutostart = true;
        else if (_wcsicmp(token, L"--no-autostart") == 0) skipAutostart = true;
        else if (action.empty()) action = token;
        else badArgs = true;
    }

    ConsoleSession console;
    if (!action.empty() || TraceEnabled()) {
        console.AttachIfNeeded();
    }

    if (badArgs) {
        PresentCommandOutput(console, "error=invalid-arguments (try --help)\n", MB_ICONWARNING);
        return ERROR_INVALID_PARAMETER;
    }

    if (action.empty()) {
        if (forceAutostart && !skipAutostart) InstallAutostart();
        else if (!skipAutostart) RefreshExistingAutostartIfPresent();

        return RunClock(console, quiet);
    }

    if (_wcsicmp(action.c_str(), L"--status") == 0) return PrintStatus(console);
    if (_wcsicmp(action.c_str(), L"--diagnose") == 0) return Diagnose(console);
    if (_wcsicmp(action.c_str(), L"--help") == 0 || _wcsicmp(action.c_str(), L"-h") == 0) {
        return PrintHelp(console);
    }
    if (_wcsicmp(action.c_str(), L"--version") == 0) {
        char out[256]{};
        std::snprintf(out, sizeof(out), "NativeDualClock %s (hook %s)\n",
                      WideToUtf8(portableVersion).c_str(), WideToUtf8(hookFileName).c_str());
        PresentCommandOutput(console, out);
        return 0;
    }
    if (_wcsicmp(action.c_str(), L"--stop") == 0) return StopRunner(console);
    if (_wcsicmp(action.c_str(), L"--install-autostart") == 0) {
        if (!InstallAutostart()) {
            DWORD error = GetLastError();
            char out[128]{};
            std::snprintf(out, sizeof(out), "autostart=failed error=%lu\n", error);
            PresentCommandOutput(console, out, MB_ICONWARNING);
            return static_cast<int>(error);
        }
        PresentCommandOutput(console, "autostart=installed\n");
        return 0;
    }
    if (_wcsicmp(action.c_str(), L"--uninstall-autostart") == 0) {
        if (!UninstallAutostart()) {
            DWORD error = GetLastError();
            char out[128]{};
            std::snprintf(out, sizeof(out), "autostart=failed error=%lu\n", error);
            PresentCommandOutput(console, out, MB_ICONWARNING);
            return static_cast<int>(error);
        }
        PresentCommandOutput(console, "autostart=removed\n");
        return 0;
    }

    PresentCommandOutput(console, "error=unknown-option (try --help)\n", MB_ICONWARNING);
    return ERROR_INVALID_PARAMETER;
}
