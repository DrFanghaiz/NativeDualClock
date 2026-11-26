#pragma once
#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <string_view>

// StartAllBack's native drawing call passes these twelve arguments to UxTheme ordinal 126.
using GlowDraw = int (WINAPI*)(HDC, PCWSTR, int, RECT*, UINT, COLORREF,
                               COLORREF, UINT, UINT, BOOL, ULONG_PTR, LPARAM);
inline GlowDraw originalGlow = nullptr;

inline void ResetLayoutMetricsCache() {}

inline bool IsFormattedClockRow(std::wstring_view text, size_t& divider, bool& isBottom) {
    if (!text.ends_with(L"    ")) return false;
    divider = text.find(L" │ ");
    if (divider == std::wstring_view::npos || divider < 7) return false;
    // Label is 2 CJK chars + 1 space, followed by HH:mm (5 chars) -> divider >= 8.
    if (text[2] != L' ') return false;
    isBottom = text.starts_with(L"北京 ");
    return true;
}

inline int DrawClockRow(HDC dc, std::wstring_view text, size_t divider, RECT bounds,
                        UINT flags, COLORREF color, COLORREF glow, UINT glowSize,
                        UINT intensity, BOOL premultiply, ULONG_PTR callback, LPARAM parameter) {
    if (text.ends_with(L"    ")) {
        text.remove_suffix(4);
    } else if (text.ends_with(L"   ")) {
        text.remove_suffix(3);
    }
    if (divider + 3 > text.size()) return -1;

    std::wstring_view timePart = text.substr(0, divider);
    std::wstring_view datePart = text.substr(divider + 3);

    SIZE timeSize{}, gapSize{}, zeroDate{}, eightDate{}, actualDate{}, bellPad{};
    if (!GetTextExtentPoint32W(dc, timePart.data(), static_cast<int>(timePart.size()), &timeSize) ||
        !GetTextExtentPoint32W(dc, L" │ ", 3, &gapSize) ||
        !GetTextExtentPoint32W(dc, L"00/00", 5, &zeroDate) ||
        !GetTextExtentPoint32W(dc, L"88/88", 5, &eightDate) ||
        !GetTextExtentPoint32W(dc, datePart.data(), static_cast<int>(datePart.size()), &actualDate) ||
        !GetTextExtentPoint32W(dc, L"   ", 3, &bellPad)) {
        return -1;
    }

    int dateWidth = std::max({zeroDate.cx, eightDate.cx, actualDate.cx});
    int totalWidth = bounds.right - bounds.left;
    // Cap the right margin so the left time column never gets clipped on narrow dates (e.g. 11/26).
    int rightPad = std::max(0, std::min<int>(bellPad.cx, totalWidth - (timeSize.cx + gapSize.cx + dateWidth)));
    bounds.right = std::max(bounds.left, bounds.right - rightPad);

    RECT date = bounds;
    RECT separator = bounds;
    RECT time = bounds;

    date.left = std::max(bounds.left, bounds.right - dateWidth);
    separator.right = date.left;
    separator.left = std::max(bounds.left, date.left - gapSize.cx);
    time.right = separator.left;

    UINT leftFlags = flags & ~(DT_CENTER | DT_RIGHT);
    originalGlow(dc, timePart.data(), static_cast<int>(timePart.size()), &time, leftFlags,
                 color, glow, glowSize, intensity, premultiply, callback, parameter);
    originalGlow(dc, L"│", 1, &separator, leftFlags | DT_CENTER,
                 color, glow, glowSize, intensity, premultiply, callback, parameter);
    return originalGlow(dc, datePart.data(), static_cast<int>(datePart.size()), &date, leftFlags,
                        color, glow, glowSize, intensity, premultiply, callback, parameter);
}
