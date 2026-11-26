#pragma once
#include <windows.h>

// v5 protocol uses distinct object names so v5 status fields never collide with v4/v3/v2/v1,
// while the runner also checks earlier events to cleanly stop/upgrade older instances.
inline constexpr wchar_t statusMappingName[] = L"Local\\NativeDualClockPortable.Status.5";
inline constexpr wchar_t runnerMutexName[] = L"Local\\NativeDualClockPortable.Runner.5";
inline constexpr wchar_t stopEventName[] = L"Local\\NativeDualClockPortable.Stop.5";
inline constexpr wchar_t menuEventName[] = L"Local\\NativeDualClockPortable.Menu.5";

inline constexpr wchar_t legacyStatusMappingPortableV4[] = L"Local\\NativeDualClockPortable.Status.4";
inline constexpr wchar_t legacyStopEventPortableV4[] = L"Local\\NativeDualClockPortable.Stop.4";
inline constexpr wchar_t legacyStatusMappingPortableV3[] = L"Local\\NativeDualClockPortable.Status.3";
inline constexpr wchar_t legacyStopEventPortableV3[] = L"Local\\NativeDualClockPortable.Stop.3";
inline constexpr wchar_t legacyStatusMappingPortableV2[] = L"Local\\NativeDualClockPortable.Status.2";
inline constexpr wchar_t legacyStopEventPortableV2[] = L"Local\\NativeDualClockPortable.Stop.2";
inline constexpr wchar_t legacyStatusMappingPortableV1[] = L"Local\\NativeDualClockPortable.Status.1";
inline constexpr wchar_t legacyStopEventPortableV1[] = L"Local\\NativeDualClockPortable.Stop.1";
inline constexpr wchar_t legacyStatusMappingInstalledV1[] = L"Local\\NativeDualClock.Status.1";
inline constexpr wchar_t legacyStopEventInstalledV1[] = L"Local\\NativeDualClock.Stop.1";

inline constexpr LONG startClock = 1;
inline constexpr LONG stopClock = 2;
inline constexpr LONG refreshClock = 3;
inline constexpr LONG pauseClock = 4;

enum ClockState : LONG {
    waiting = 0,
    running = 1,
    stopped = 2,
    failed = -1,
};

enum ClockBackend : LONG {
    backendNone = 0,
    backendStartAllBack = 1,
    backendWin11Native = 2,
    backendWin10Native = 3,
};

struct ClockStatus {
    volatile LONG state;
    volatile LONG error;
    volatile LONG observed;
    volatile LONG desired;
    volatile LONG backend;
    volatile LONG monitorCount;
    volatile LONG menuX;
    volatile LONG menuY;
    DWORD explorerPid;
    DWORD runnerPid;
    wchar_t moduleName[64];
    wchar_t firstTopText[64];
    wchar_t firstBottomText[64];
};

struct LegacyClockStatusV2 {
    volatile LONG state;
    volatile LONG error;
    volatile LONG observed;
    volatile LONG desired;
    volatile LONG backend;
    volatile LONG monitorCount;
    DWORD explorerPid;
    DWORD runnerPid;
    wchar_t moduleName[64];
    wchar_t firstTopText[64];
    wchar_t firstBottomText[64];
};

struct LegacyClockStatusV1 {
    volatile LONG state;
    volatile LONG error;
    volatile LONG observed;
    volatile LONG desired;
    DWORD explorerPid;
    DWORD runnerPid;
    wchar_t firstText[100];
};
