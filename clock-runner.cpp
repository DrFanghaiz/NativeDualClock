#include "clock-protocol.hpp"
#include "clock-loader.hpp"
#include <cstdio>
#include <cwchar>
#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR command, int) {
    if (wcscmp(command, L"--status") == 0) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* out = nullptr;
            freopen_s(&out, "CONOUT$", "w", stdout);
        }
        HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, statusMappingName);
        if (!mapping) { std::puts("state=not-running"); return ERROR_NOT_FOUND; }
        auto data = static_cast<const ClockStatus*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(ClockStatus)));
        if (!data) return GetLastError();
        char top[256]{}, bottom[256]{};
        WideCharToMultiByte(CP_UTF8, 0, data->firstTopText, -1, top, sizeof(top), nullptr, nullptr);
        WideCharToMultiByte(CP_UTF8, 0, data->firstBottomText, -1, bottom, sizeof(bottom), nullptr, nullptr);
        std::printf("state=%ld\nerror=%ld\nobserved=%ld\nbackend=%ld\nexplorerPid=%lu\nrunnerPid=%lu\nfirstTopText=%s\nfirstBottomText=%s\n",
                    data->state, data->error, data->observed, data->backend,
                    data->explorerPid, data->runnerPid, top, bottom);
        UnmapViewOfFile(data);
        CloseHandle(mapping);
        return 0;
    }
    if (wcscmp(command, L"--stop") == 0) {
        HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, stopEventName);
        if (!event) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : GetLastError();
        HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, statusMappingName);
        if (!mapping) return GetLastError();
        auto data = static_cast<const ClockStatus*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(ClockStatus)));
        if (!data) return GetLastError();
        HANDLE runner = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, data->runnerPid);
        UnmapViewOfFile(data);
        CloseHandle(mapping);
        if (!runner) return GetLastError();
        if (!SetEvent(event)) return GetLastError();
        CloseHandle(event);
        DWORD wait = WaitForSingleObject(runner, 10000);
        DWORD exitCode = 0;
        if (wait != WAIT_OBJECT_0) return wait == WAIT_FAILED ? GetLastError() : ERROR_TIMEOUT;
        if (!GetExitCodeProcess(runner, &exitCode)) return GetLastError();
        CloseHandle(runner);
        return exitCode;
    }
    if (*command) return ERROR_INVALID_PARAMETER;
    HANDLE mutex = CreateMutexW(nullptr, TRUE, runnerMutexName);
    if (!mutex) return GetLastError();
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(mutex); return 0; }
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, stopEventName);
    if (!stop) return GetLastError();
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(ClockStatus), statusMappingName);
    if (!mapping) return GetLastError();
    auto status = static_cast<ClockStatus*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ClockStatus)));
    if (!status) return GetLastError();
    status->runnerPid = GetCurrentProcessId();
    InterlockedExchange(&status->state, waiting);
    wchar_t path[32768]{};
    DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!length || length == ARRAYSIZE(path)) return ERROR_BAD_PATHNAME;
    *wcsrchr(path, L'\\') = 0;
    std::wstring libraryPath = std::wstring(path) + L"\\NativeDualClockHook-2.2.0.dll";
    HMODULE library = LoadLibraryExW(libraryPath.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) return GetLastError();
    auto control = reinterpret_cast<BYTE*>(GetProcAddress(library, "ClockControl"));
    if (!control) return GetLastError();
    size_t controlOffset = static_cast<size_t>(control - reinterpret_cast<BYTE*>(library));
    HANDLE process = nullptr;
    BYTE* remoteControl = nullptr;
    DWORD attachedPid = 0;
    bool uncertain = false;
    int exitCode = 0;
    bool quitting = false;
    while (!quitting) {
        HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
        DWORD pid = 0;
        if (taskbar) GetWindowThreadProcessId(taskbar, &pid);
        if (pid != attachedPid) {
            if (process) { CloseHandle(process); process = nullptr; }
            remoteControl = nullptr;
            uncertain = false;
            attachedPid = pid;
            status->explorerPid = pid;
            InterlockedExchange(&status->observed, 0);
            InterlockedExchange(&status->error, 0);
            InterlockedExchange(&status->state, waiting);
            InterlockedExchange(&status->desired, startClock);
        }
        if (pid && status->state == waiting) {
            DWORD error = 0;
            if (!process) {
                process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                      PROCESS_VM_READ | PROCESS_VM_WRITE | SYNCHRONIZE, FALSE, pid);
                if (!process) error = GetLastError();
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
            if (error) {
                InterlockedExchange(&status->error, static_cast<LONG>(error));
                InterlockedExchange(&status->state, failed);
                exitCode = static_cast<int>(error);
                break;
            }
        }
        if (status->state == failed) {
            exitCode = static_cast<int>(status->error ? status->error : ERROR_GEN_FAILURE);
            break;
        }
        DWORD wait = WaitForSingleObject(stop, 2000);
        if (wait == WAIT_OBJECT_0) quitting = true;
        if (wait == WAIT_FAILED) { exitCode = static_cast<int>(GetLastError()); quitting = true; }
    }
    if (quitting) {
        InterlockedExchange(&status->desired, stopClock);
        if (uncertain) exitCode = ERROR_IO_PENDING;
        else if (process && remoteControl && WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
            DWORD result = 0;
            if (!InvokeRemote(process, remoteControl, nullptr, result, uncertain)) exitCode = static_cast<int>(GetLastError());
            else exitCode = static_cast<int>(result);
        } else InterlockedExchange(&status->state, stopped);
    }
    if (process) CloseHandle(process);
    UnmapViewOfFile(status);
    CloseHandle(mapping);
    CloseHandle(stop);
    FreeLibrary(library);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return exitCode;
}
