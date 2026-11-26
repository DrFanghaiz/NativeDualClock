#include "clock-time.hpp"
#include "clock-layout.hpp"
#include "clock-profiles.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

struct DrawCall {
    std::wstring text;
    RECT bounds;
    UINT flags;
    COLORREF color;
};

DrawCall calls[3]{};
int drawCount = 0;

int WINAPI TestDraw(HDC, PCWSTR text, int count, RECT* bounds, UINT flags,
                    COLORREF color, COLORREF, UINT, UINT, BOOL, ULONG_PTR, LPARAM) {
    calls[drawCount++] = {std::wstring(text, static_cast<size_t>(count)), *bounds, flags, color};
    return 1;
}

std::vector<BYTE> BuildSyntheticMappedPe(bool includeUxTheme126, bool useDelayImport = false) {
    std::vector<BYTE> image(0x4000, 0);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image.data());
    dos->e_magic = IMAGE_DOS_SIGNATURE;
    dos->e_lfanew = 0x80;

    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(image.data() + dos->e_lfanew);
    nt->Signature = IMAGE_NT_SIGNATURE;
    nt->FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    nt->FileHeader.NumberOfSections = 1;
    nt->FileHeader.TimeDateStamp = 0x6b001234;
    nt->FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
    nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt->OptionalHeader.SizeOfImage = static_cast<DWORD>(image.size());
    nt->OptionalHeader.SizeOfHeaders = 0x400;

    auto writeStr = [&](size_t rva, const char* s) {
        std::memcpy(image.data() + rva, s, std::strlen(s) + 1);
    };

    // Strings & Hint/Name entries
    writeStr(0x1000, "KERNEL32.dll");
    writeStr(0x1040, "UxTheme.dll");
    writeStr(0x1102, "GetTimeFormatEx");
    writeStr(0x1142, "GetDateFormatEx");

    // INT at 0x1200 (KERNEL32) & 0x1240 (UxTheme), IAT at 0x2000 & 0x2040
    auto* k32Int = reinterpret_cast<ULONGLONG*>(image.data() + 0x1200);
    k32Int[0] = 0x1100; // Hint/Name RVA for GetTimeFormatEx
    k32Int[1] = 0x1140; // Hint/Name RVA for GetDateFormatEx
    k32Int[2] = 0;

    auto* k32Iat = reinterpret_cast<ULONGLONG*>(image.data() + 0x2000);
    k32Iat[0] = 0x7ff800001111ull; // Simulated resolved address in memory
    k32Iat[1] = 0x7ff800002222ull;
    k32Iat[2] = 0;

    if (!useDelayImport) {
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = 0x1400;
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = sizeof(IMAGE_IMPORT_DESCRIPTOR) * 3;
        auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(image.data() + 0x1400);
        desc[0].OriginalFirstThunk = 0x1200;
        desc[0].Name = 0x1000;
        desc[0].FirstThunk = 0x2000;

        if (includeUxTheme126) {
            auto* uxInt = reinterpret_cast<ULONGLONG*>(image.data() + 0x1240);
            uxInt[0] = IMAGE_ORDINAL_FLAG64 | 126ull;
            uxInt[1] = 0;
            auto* uxIat = reinterpret_cast<ULONGLONG*>(image.data() + 0x2040);
            uxIat[0] = 0x7ff800003333ull;
            uxIat[1] = 0;

            desc[1].OriginalFirstThunk = 0x1240;
            desc[1].Name = 0x1040;
            desc[1].FirstThunk = 0x2040;
        }
    } else {
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress = 0x1500;
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].Size = sizeof(PeDelayImportDescriptor) * 2;
        auto* ddesc = reinterpret_cast<PeDelayImportDescriptor*>(image.data() + 0x1500);
        ddesc[0].attributes = 1;
        ddesc[0].dllNameRva = 0x1000;
        ddesc[0].intRva = 0x1200;
        ddesc[0].iatRva = 0x2000;
    }

    return image;
}

int main() {
    if (!EnsureBuiltinZones()) {
        std::fprintf(stderr, "EnsureBuiltinZones failed\n");
        return 1;
    }

    DYNAMIC_TIME_ZONE_INFORMATION eastern = easternZone;
    DYNAMIC_TIME_ZONE_INFORMATION china = beijingZone;
    DYNAMIC_TIME_ZONE_INFORMATION pacific{};
    bool hasPacific = FindZone(L"Pacific Standard Time", pacific);

    struct Case {
        WORD year, month, day, hour, minute;
        PCWSTR top;
        PCWSTR bottom;
    };
    const Case cases[] = {
        // Summer EDT (UTC-4) vs Beijing (UTC+8): cross-day!
        {2026, 7, 15, 16, 5,  L"美东 12:05 │ 07/15", L"北京 00:05 │ 07/16"},
        // Winter EST (UTC-5) vs Beijing (UTC+8): cross-day!
        {2026, 12, 15, 17, 5, L"美东 12:05 │ 12/15", L"北京 01:05 │ 12/16"},
        // Spring forward DST boundary
        {2026, 3, 8, 6, 59,   L"美东 01:59 │ 03/08", L"北京 14:59 │ 03/08"},
        {2026, 3, 8, 7, 0,    L"美东 03:00 │ 03/08", L"北京 15:00 │ 03/08"},
        // Fall back DST boundary
        {2026, 11, 1, 5, 59,  L"美东 01:59 │ 11/01", L"北京 13:59 │ 11/01"},
        {2026, 11, 1, 6, 0,   L"美东 01:00 │ 11/01", L"北京 14:00 │ 11/01"},
        // New Year's Eve cross-year boundary!
        {2026, 12, 31, 23, 30, L"美东 18:30 │ 12/31", L"北京 07:30 │ 01/01"},
        {2026, 1, 1, 2, 30,    L"美东 21:30 │ 12/31", L"北京 10:30 │ 01/01"},
    };

    int passed = 0;
    for (const auto& c : cases) {
        SYSTEMTIME utc{c.year, c.month, 0, c.day, c.hour, c.minute, 0, 0};
        wchar_t output[100]{};
        for (bool bottom : {false, true}) {
            // Padded mode (StartAllBack)
            int count = FormatClockRow(utc, eastern, bottom, true, output, 100);
            std::wstring expectedPadded = std::wstring(bottom ? c.bottom : c.top) + L"    ";
            if (!count || wcscmp(output, expectedPadded.c_str()) != 0 ||
                count != static_cast<int>(expectedPadded.size()) + 1) {
                std::fprintf(stderr, "Padded format test failed: %u-%u %u:%u row=%d\n",
                             c.month, c.day, c.hour, c.minute, bottom);
                return 1;
            }
            ++passed;

            // Unpadded mode (Windows Native XAML / Win10)
            count = FormatClockRow(utc, eastern, bottom, false, output, 100);
            std::wstring expectedPlain = std::wstring(bottom ? c.bottom : c.top);
            if (!count || wcscmp(output, expectedPlain.c_str()) != 0 ||
                count != static_cast<int>(expectedPlain.size()) + 1) {
                std::fprintf(stderr, "Unpadded format test failed: %u-%u %u:%u row=%d\n",
                             c.month, c.day, c.hour, c.minute, bottom);
                return 1;
            }
            ++passed;
        }
    }

    // Smart swap test: when system timezone IS China Standard Time, top row must switch to Eastern!
    {
        SYSTEMTIME utc{2026, 11, 0, 26, 2, 56, 0, 0};
        wchar_t topOut[100]{}, bottomOut[100]{};
        if (!FormatClockRow(utc, china, false, false, topOut, 100) ||
            !FormatClockRow(utc, china, true, false, bottomOut, 100)) return 1;
        if (wcscmp(topOut, L"美东 21:56 │ 11/25") != 0 ||
            wcscmp(bottomOut, L"北京 10:56 │ 11/26") != 0) {
            std::fprintf(stderr, "Smart China->Eastern swap failed\n");
            return 1;
        }
        ++passed;
    }

    // Third timezone test (Pacific -> 美西 + 北京)
    if (hasPacific) {
        SYSTEMTIME utc{2026, 11, 0, 26, 2, 56, 0, 0};
        wchar_t topOut[100]{};
        if (!FormatClockRow(utc, pacific, false, false, topOut, 100) ||
            wcscmp(topOut, L"美西 18:56 │ 11/25") != 0) {
            std::fprintf(stderr, "Pacific label test failed\n");
            return 1;
        }
        ++passed;
    }

    // Hover tooltip test
    {
        SYSTEMTIME utc{2026, 11, 0, 26, 2, 56, 0, 0};
        wchar_t tip[128]{};
        int len = FormatClockTooltip(utc, eastern, tip, ARRAYSIZE(tip));
        if (len <= 0 || wcsstr(tip, L"美东 2026-11-25") == nullptr ||
            wcsstr(tip, L"北京 2026-11-26") == nullptr) {
            std::fprintf(stderr, "Tooltip test failed\n");
            return 1;
        }
        ++passed;
    }

    // Weekday-only format detection tests
    if (!IsWeekdayOnlyFormat(L"dddd") || !IsWeekdayOnlyFormat(L"ddd") ||
        !IsWeekdayOnlyFormat(L" dddd ") || IsWeekdayOnlyFormat(nullptr) ||
        IsWeekdayOnlyFormat(L"") || IsWeekdayOnlyFormat(L"MM/dd") ||
        IsWeekdayOnlyFormat(L"yyyy-MM-dd dddd") || IsWeekdayOnlyFormat(L"d")) {
        std::fprintf(stderr, "Weekday format filter test failed\n");
        return 1;
    }
    ++passed;

    // Buffer contract checks
    {
        SYSTEMTIME utc{2026, 7, 0, 15, 16, 5, 0, 0};
        int required = FormatClockRow(utc, eastern, false, true, nullptr, 0);
        if (required != static_cast<int>(wcslen(cases[0].top)) + 5) return 1;
        ++passed;

        wchar_t small[2] = {L'X', L'Y'};
        if (FormatClockRow(utc, eastern, false, true, small, 2) != 0 ||
            GetLastError() != ERROR_INSUFFICIENT_BUFFER || small[0] != L'X' || small[1] != L'Y') return 1;
        ++passed;

        wchar_t exact[100]{};
        if (FormatClockRow(utc, eastern, false, true, exact, required) != required ||
            exact[required - 1] != 0) return 1;
        ++passed;
    }

    // GDI layout & cached metrics alignment checks
    {
        HDC dc = CreateCompatibleDC(nullptr);
        if (!dc) return 1;
        HGDIOBJ previous = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
        ResetLayoutMetricsCache();
        originalGlow = TestDraw;

        RECT bounds{0, 0, 180, 48};
        std::wstring_view top = L"美东 08:33 │ 11/25    ";
        std::wstring_view bottom = L"北京 20:33 │ 11/26    ";

        size_t topDiv = 0, botDiv = 0;
        bool topIsBot = true, botIsBot = false;
        if (!IsFormattedClockRow(top, topDiv, topIsBot) || topIsBot) return 1;
        if (!IsFormattedClockRow(bottom, botDiv, botIsBot) || !botIsBot) return 1;
        ++passed;

        drawCount = 0;
        DrawClockRow(dc, top, topDiv, bounds, DT_SINGLELINE | DT_CENTER, 0x123456, 0, 0, 0, FALSE, 0, 0);
        if (drawCount != 3 || calls[0].text != L"美东 08:33" || calls[1].text != L"│" || calls[2].text != L"11/25") return 1;
        ++passed;

        RECT timeRect = calls[0].bounds, sepRect = calls[1].bounds, dateRect = calls[2].bounds;
        drawCount = 0;
        // Second call exercises the HFONT metrics cache path!
        DrawClockRow(dc, bottom, botDiv, bounds, DT_SINGLELINE | DT_CENTER | DT_BOTTOM, 0x123456, 0, 0, 0, FALSE, 0, 0);
        if (drawCount != 3 || calls[0].text != L"北京 20:33" || calls[2].text != L"11/26") return 1;
        ++passed;

        if (calls[0].bounds.left != timeRect.left || calls[0].bounds.right != timeRect.right ||
            calls[1].bounds.left != sepRect.left || calls[2].bounds.left != dateRect.left) return 1;
        ++passed;

        if (timeRect.right > sepRect.left || sepRect.right > dateRect.left || dateRect.right >= bounds.right) return 1;
        ++passed;

        if ((calls[0].flags & (DT_CENTER | DT_RIGHT)) || !(calls[0].flags & DT_BOTTOM) || calls[0].color != 0x123456) return 1;
        ++passed;

        // Narrow-date layout check: "11/11" measured width must never clip left time text ("美东 00:46").
        std::wstring_view narrowRow = L"美东 00:46 │ 11/11    ";
        SIZE measuredRow{}, timeOnly{};
        if (!GetTextExtentPoint32W(dc, narrowRow.data(), static_cast<int>(narrowRow.size()), &measuredRow) ||
            !GetTextExtentPoint32W(dc, L"美东 00:46", 8, &timeOnly)) return 1;
        size_t narrowDiv = 0;
        bool narrowBot = true;
        if (!IsFormattedClockRow(narrowRow, narrowDiv, narrowBot) || narrowBot) return 1;
        RECT narrowBounds{0, 0, measuredRow.cx, 48};
        drawCount = 0;
        DrawClockRow(dc, narrowRow, narrowDiv, narrowBounds, DT_SINGLELINE | DT_CENTER,
                     0x123456, 0, 0, 0, FALSE, 0, 0);
        if (drawCount != 3 || (calls[0].bounds.right - calls[0].bounds.left) < timeOnly.cx) {
            std::fprintf(stderr, "Narrow date clipped time column: got=%ld need=%ld\n",
                         calls[0].bounds.right - calls[0].bounds.left, timeOnly.cx);
            return 1;
        }
        ++passed;

        SelectObject(dc, previous);
        DeleteDC(dc);
    }

    // Dynamic PE Import & Delay-Import resolver checks
    {
        auto sabPe = BuildSyntheticMappedPe(true, false);
        ClockImportSlots sabSlots{};
        if (!ResolveLoadedModuleImports(sabPe.data(), sabSlots) || !sabSlots.HasStartAllBackSet() ||
            sabSlots.timeSlotRva != 0x2000 || sabSlots.dateSlotRva != 0x2008 || sabSlots.drawSlotRva != 0x2040) {
            std::fprintf(stderr, "Synthetic StartAllBack PE import test failed\n");
            return 1;
        }
        ++passed;

        auto nativePe = BuildSyntheticMappedPe(false, false);
        ClockImportSlots nativeSlots{};
        if (!ResolveLoadedModuleImports(nativePe.data(), nativeSlots) || !nativeSlots.HasTimeAndDate() ||
            nativeSlots.HasStartAllBackSet() || nativeSlots.drawSlotRva != 0) {
            std::fprintf(stderr, "Synthetic Native PE import test failed\n");
            return 1;
        }
        ++passed;

        auto delayPe = BuildSyntheticMappedPe(false, true);
        ClockImportSlots delaySlots{};
        if (!ResolveLoadedModuleImports(delayPe.data(), delaySlots) || !delaySlots.HasTimeAndDate() ||
            delaySlots.timeSlotRva != 0x2000 || delaySlots.dateSlotRva != 0x2008) {
            std::fprintf(stderr, "Synthetic Delay-Import PE test failed\n");
            return 1;
        }
        ++passed;

        std::vector<BYTE> emptyPe(256, 0);
        ClockImportSlots badSlots{};
        if (ResolveFileImports(emptyPe.data(), emptyPe.size(), badSlots)) return 1;
        ++passed;
    }

    std::printf("PASS %d checks; FAIL 0\n", passed);
    return 0;
}
