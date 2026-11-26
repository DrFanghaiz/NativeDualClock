#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <string>

BYTE* FindRemoteModule(DWORD pid, PCWSTR path) {
    HANDLE snapshot = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 10; ++attempt) {
        snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snapshot != INVALID_HANDLE_VALUE || GetLastError() != ERROR_BAD_LENGTH) break;
    }
    if (snapshot == INVALID_HANDLE_VALUE) return nullptr;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    BYTE* result = nullptr;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (!_wcsicmp(entry.szExePath, path)) { result = entry.modBaseAddr; break; }
        } while (Module32NextW(snapshot, &entry));
    }
    DWORD error = GetLastError();
    CloseHandle(snapshot);
    if (!result) SetLastError(error == ERROR_NO_MORE_FILES ? ERROR_MOD_NOT_FOUND : error);
    return result;
}

bool InvokeRemote(HANDLE process, BYTE* function, LPVOID argument, DWORD& result, bool& uncertain) {
    HANDLE thread = CreateRemoteThread(process, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(function), argument, 0, nullptr);
    if (!thread) return false;
    DWORD wait = WaitForSingleObject(thread, 10000);
    if (wait != WAIT_OBJECT_0) {
        DWORD error = wait == WAIT_FAILED ? GetLastError() : ERROR_TIMEOUT;
        uncertain = true;
        CloseHandle(thread);
        SetLastError(error);
        return false;
    }
    BOOL read = GetExitCodeThread(thread, &result);
    DWORD error = GetLastError();
    CloseHandle(thread);
    if (!read) SetLastError(error);
    return read;
}

BYTE* LoadClockModule(HANDLE process, DWORD pid, PCWSTR libraryPath, bool& uncertain) {
    if (auto existing = FindRemoteModule(pid, libraryPath)) return existing;
    if (GetLastError() != ERROR_MOD_NOT_FOUND) return nullptr;
    auto loadLibrary = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    if (!loadLibrary) return nullptr;
    HMODULE owner;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<PCWSTR>(loadLibrary), &owner)) return nullptr;
    wchar_t ownerPath[32768];
    DWORD length = GetModuleFileNameW(owner, ownerPath, ARRAYSIZE(ownerPath));
    if (!length || length == ARRAYSIZE(ownerPath)) { SetLastError(ERROR_BAD_PATHNAME); return nullptr; }
    BYTE* remoteOwner = FindRemoteModule(pid, ownerPath);
    if (!remoteOwner) return nullptr;
    BYTE* remoteLoader = remoteOwner + (reinterpret_cast<BYTE*>(loadLibrary) - reinterpret_cast<BYTE*>(owner));
    SIZE_T bytes = (wcslen(libraryPath) + 1) * sizeof(wchar_t);
    LPVOID pathMemory = VirtualAllocEx(process, nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!pathMemory) return nullptr;
    SIZE_T written;
    if (!WriteProcessMemory(process, pathMemory, libraryPath, bytes, &written) || written != bytes) {
        DWORD error = GetLastError();
        VirtualFreeEx(process, pathMemory, 0, MEM_RELEASE);
        SetLastError(error ? error : ERROR_WRITE_FAULT);
        return nullptr;
    }
    DWORD ignored;
    bool completed = InvokeRemote(process, remoteLoader, pathMemory, ignored, uncertain);
    DWORD error = GetLastError();
    // A timed-out loader may still read its path; retain that allocation until Explorer exits.
    if (!uncertain && !VirtualFreeEx(process, pathMemory, 0, MEM_RELEASE)) return nullptr;
    if (!completed) { SetLastError(error); return nullptr; }
    return FindRemoteModule(pid, libraryPath);
}
