#pragma once
#include <windows.h>
#include <cwchar>
#include <cstring>
#include <string>

using TimeFormat = decltype(&GetTimeFormatEx);
inline TimeFormat originalTimeFormat = GetTimeFormatEx;
inline DYNAMIC_TIME_ZONE_INFORMATION beijingZone{};
inline DYNAMIC_TIME_ZONE_INFORMATION easternZone{};
inline SRWLOCK zoneCacheLock = SRWLOCK_INIT;
inline DYNAMIC_TIME_ZONE_INFORMATION cachedSystemZone{};
inline ULONGLONG cachedZoneTick = 0;
inline bool builtinZonesReady = false;
inline bool systemZoneReady = false;

inline bool FindZone(PCWSTR key, DYNAMIC_TIME_ZONE_INFORMATION& zone) {
    DWORD status = ERROR_SUCCESS;
    for (DWORD index = 0;
         (status = EnumDynamicTimeZoneInformation(index, &zone)) == ERROR_SUCCESS;
         ++index) {
        if (wcscmp(zone.TimeZoneKeyName, key) == 0) return true;
    }
    SetLastError(status == ERROR_NO_MORE_ITEMS ? ERROR_NOT_FOUND : status);
    return false;
}

inline bool EnsureBuiltinZones() {
    AcquireSRWLockExclusive(&zoneCacheLock);
    if (!builtinZonesReady) {
        builtinZonesReady = FindZone(L"China Standard Time", beijingZone) &&
                            FindZone(L"Eastern Standard Time", easternZone);
    }
    bool ok = builtinZonesReady;
    ReleaseSRWLockExclusive(&zoneCacheLock);
    return ok;
}

// Avoid querying kernel/registry timezone metadata on every hover-glow animation frame.
inline bool GetCachedSystemZone(DYNAMIC_TIME_ZONE_INFORMATION& out, bool forceRefresh = false) {
    ULONGLONG now = GetTickCount64();
    if (!forceRefresh) {
        AcquireSRWLockShared(&zoneCacheLock);
        if (systemZoneReady && (now - cachedZoneTick) < 5000ull) {
            out = cachedSystemZone;
            ReleaseSRWLockShared(&zoneCacheLock);
            return true;
        }
        ReleaseSRWLockShared(&zoneCacheLock);
    }
    DYNAMIC_TIME_ZONE_INFORMATION fresh{};
    if (GetDynamicTimeZoneInformation(&fresh) == TIME_ZONE_ID_INVALID) return false;
    AcquireSRWLockExclusive(&zoneCacheLock);
    cachedSystemZone = fresh;
    cachedZoneTick = now;
    systemZoneReady = true;
    out = cachedSystemZone;
    ReleaseSRWLockExclusive(&zoneCacheLock);
    return true;
}

// Keep all labels strictly 2 CJK characters + 1 trailing space so top and bottom rows
// align to identical column widths even in DirectWrite/XAML native taskbars.
inline PCWSTR FriendlyZoneLabel(PCWSTR keyName) {
    if (!keyName || !*keyName) return L"本地 ";
    if (wcscmp(keyName, L"Eastern Standard Time") == 0 ||
        wcscmp(keyName, L"US Eastern Standard Time") == 0) return L"美东 ";
    if (wcscmp(keyName, L"China Standard Time") == 0 ||
        wcscmp(keyName, L"Taipei Standard Time") == 0) return L"北京 ";
    if (wcscmp(keyName, L"Pacific Standard Time") == 0) return L"美西 ";
    if (wcscmp(keyName, L"Central Standard Time") == 0) return L"美中 ";
    if (wcscmp(keyName, L"Mountain Standard Time") == 0 ||
        wcscmp(keyName, L"US Mountain Standard Time") == 0) return L"山地 ";
    if (wcscmp(keyName, L"GMT Standard Time") == 0 ||
        wcscmp(keyName, L"UTC") == 0) return L"伦敦 ";
    if (wcscmp(keyName, L"Tokyo Standard Time") == 0) return L"东京 ";
    if (wcscmp(keyName, L"Korea Standard Time") == 0) return L"首尔 ";
    if (wcscmp(keyName, L"AUS Eastern Standard Time") == 0) return L"悉尼 ";
    if (wcscmp(keyName, L"W. Europe Standard Time") == 0 ||
        wcscmp(keyName, L"Central Europe Standard Time") == 0 ||
        wcscmp(keyName, L"Romance Standard Time") == 0) return L"欧洲 ";
    return L"本地 ";
}

inline void ResolveZonePair(const DYNAMIC_TIME_ZONE_INFORMATION& systemZone,
                            const DYNAMIC_TIME_ZONE_INFORMATION*& topZone,
                            PCWSTR& topLabel,
                            const DYNAMIC_TIME_ZONE_INFORMATION*& bottomZone,
                            PCWSTR& bottomLabel) {
    // When the machine itself is on China time, show US Eastern on top and Beijing on bottom
    // instead of duplicating Beijing time on both rows.
    if (wcscmp(systemZone.TimeZoneKeyName, L"China Standard Time") == 0 &&
        easternZone.TimeZoneKeyName[0] != 0) {
        topZone = &easternZone;
        topLabel = L"美东 ";
        bottomZone = &systemZone;
        bottomLabel = L"北京 ";
        return;
    }
    topZone = &systemZone;
    topLabel = FriendlyZoneLabel(systemZone.TimeZoneKeyName);
    bottomZone = &beijingZone;
    bottomLabel = L"北京 ";
}

inline int CopyFormattedText(const std::wstring& text, PWSTR output, int capacity) {
    int required = static_cast<int>(text.size()) + 1;
    if (capacity == 0) return required;
    if (capacity < 0 || !output) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (capacity < required) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    wmemcpy(output, text.c_str(), static_cast<size_t>(required));
    return required;
}

// Symmetrical two-row clock format:
//   Row 0 (top):    "<TopLabel> HH:mm │ MM/DD" (+ "    " in StartAllBack mode)
//   Row 1 (bottom): "北京 HH:mm │ MM/DD"       (+ "    " in StartAllBack mode)
// Both rows carry their own calendar month/day so cross-day timezone differences are unmistakable.
inline int FormatClockRow(const SYSTEMTIME& utc,
                          const DYNAMIC_TIME_ZONE_INFORMATION& systemZone,
                          bool secondRow,
                          bool padRight,
                          PWSTR output, int capacity) {
    const DYNAMIC_TIME_ZONE_INFORMATION* topZone = nullptr;
    const DYNAMIC_TIME_ZONE_INFORMATION* bottomZone = nullptr;
    PCWSTR topLabel = nullptr;
    PCWSTR bottomLabel = nullptr;
    ResolveZonePair(systemZone, topZone, topLabel, bottomZone, bottomLabel);

    const DYNAMIC_TIME_ZONE_INFORMATION* targetZone = secondRow ? bottomZone : topZone;
    PCWSTR label = secondRow ? bottomLabel : topLabel;
    if (!targetZone || targetZone->TimeZoneKeyName[0] == 0) {
        SetLastError(ERROR_NOT_READY);
        return 0;
    }

    SYSTEMTIME converted{};
    if (!SystemTimeToTzSpecificLocalTimeEx(targetZone, &utc, &converted)) return 0;

    wchar_t time[16]{};
    wchar_t date[16]{};
    if (!originalTimeFormat(LOCALE_NAME_INVARIANT, TIME_NOSECONDS, &converted, L"HH:mm", time, 16)) {
        return 0;
    }
    std::swprintf(date, ARRAYSIZE(date), L"%02u/%02u", converted.wMonth, converted.wDay);

    std::wstring text = std::wstring(label) + time + L" │ " + date;
    // Four trailing spaces give StartAllBack 1 space of width slack on narrow dates (e.g. 11/11, 11/26)
    // while DrawClockRow reserves 3 spaces as the notification-bell right margin.
    if (padRight) text += L"    ";
    return CopyFormattedText(text, output, capacity);
}

inline int FormatClockRow(const SYSTEMTIME& utc,
                          const DYNAMIC_TIME_ZONE_INFORMATION& systemZone,
                          bool secondRow,
                          PWSTR output, int capacity) {
    return FormatClockRow(utc, systemZone, secondRow, true, output, capacity);
}

inline PCWSTR WeekdayShortLabel(WORD dayOfWeek) {
    static constexpr PCWSTR names[7] = {
        L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六"
    };
    return names[dayOfWeek % 7];
}

// Hover tooltip format for DATE_LONGDATE queries: includes full YYYY-MM-DD and weekday for both zones.
inline int FormatClockTooltip(const SYSTEMTIME& utc,
                              const DYNAMIC_TIME_ZONE_INFORMATION& systemZone,
                              PWSTR output, int capacity) {
    const DYNAMIC_TIME_ZONE_INFORMATION* topZone = nullptr;
    const DYNAMIC_TIME_ZONE_INFORMATION* bottomZone = nullptr;
    PCWSTR topLabel = nullptr;
    PCWSTR bottomLabel = nullptr;
    ResolveZonePair(systemZone, topZone, topLabel, bottomZone, bottomLabel);
    if (!topZone || !bottomZone || bottomZone->TimeZoneKeyName[0] == 0) {
        SetLastError(ERROR_NOT_READY);
        return 0;
    }

    SYSTEMTIME topTime{}, bottomTime{};
    if (!SystemTimeToTzSpecificLocalTimeEx(topZone, &utc, &topTime) ||
        !SystemTimeToTzSpecificLocalTimeEx(bottomZone, &utc, &bottomTime)) {
        return 0;
    }

    wchar_t buffer[96]{};
    std::swprintf(buffer, ARRAYSIZE(buffer),
                  L"%ls%04u-%02u-%02u %ls %02u:%02u │ %ls%04u-%02u-%02u %ls %02u:%02u",
                  topLabel, topTime.wYear, topTime.wMonth, topTime.wDay,
                  WeekdayShortLabel(topTime.wDayOfWeek), topTime.wHour, topTime.wMinute,
                  bottomLabel, bottomTime.wYear, bottomTime.wMonth, bottomTime.wDay,
                  WeekdayShortLabel(bottomTime.wDayOfWeek), bottomTime.wHour, bottomTime.wMinute);
    return CopyFormattedText(buffer, output, capacity);
}

// Detects pure weekday format strings such as "ddd" or "dddd" so 3-line taskbars keep their
// native weekday middle row while short-date rows get the dual-clock bottom row.
inline bool IsWeekdayOnlyFormat(PCWSTR format) {
    if (!format || !*format) return false;
    int dayLetters = 0;
    bool inQuotes = false;
    for (const wchar_t* p = format; *p; ++p) {
        wchar_t ch = *p;
        if (ch == L'\'') {
            inQuotes = !inQuotes;
            continue;
        }
        if (inQuotes || ch == L' ' || ch == L'\t') continue;
        if (ch == L'd' || ch == L'D') {
            ++dayLetters;
        } else {
            return false;
        }
    }
    return dayLetters >= 3;
}
