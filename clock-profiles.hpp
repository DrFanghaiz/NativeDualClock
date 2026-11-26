#pragma once
// Dynamic PE Import & Delay-Import resolver for StartAllBack and Windows native taskbar modules.
//
// Replaces the brittle per-build offset table: by walking IMAGE_DIRECTORY_ENTRY_IMPORT (and
// IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT as fallback) with strict bounds checks, any x64 build of
// StartAllBackX64.dll, SystemTray.dll, Taskbar.View.dll, taskbar.dll or explorer.exe can be
// inspected and hooked without hardcoded RVAs or timestamps.
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstring>

struct PeDelayImportDescriptor {
    DWORD attributes;
    DWORD dllNameRva;
    DWORD moduleHandleRva;
    DWORD iatRva;
    DWORD intRva;
    DWORD boundIatRva;
    DWORD unloadIatRva;
    DWORD timeStamp;
};

struct PeImage {
    const BYTE* base = nullptr;
    size_t size = 0;
    bool mapped = false;

    const IMAGE_NT_HEADERS64* Nt() const {
        if (!base) return nullptr;
        if (!mapped && size < sizeof(IMAGE_DOS_HEADER)) return nullptr;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0) return nullptr;
        size_t ntOffset = static_cast<size_t>(dos->e_lfanew);
        if (!mapped && (ntOffset > size || size - ntOffset < sizeof(IMAGE_NT_HEADERS64))) return nullptr;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + ntOffset);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
        if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return nullptr;
        size_t sectionsEnd = ntOffset + FIELD_OFFSET(IMAGE_NT_HEADERS64, OptionalHeader) +
                             nt->FileHeader.SizeOfOptionalHeader +
                             static_cast<size_t>(nt->FileHeader.NumberOfSections) * sizeof(IMAGE_SECTION_HEADER);
        if (!mapped && sectionsEnd > size) return nullptr;
        return nt;
    }

    size_t ImageSize() const {
        const IMAGE_NT_HEADERS64* nt = Nt();
        return nt ? static_cast<size_t>(nt->OptionalHeader.SizeOfImage) : 0;
    }

    const BYTE* Ptr(size_t rva, size_t minBytes = 1) const {
        const IMAGE_NT_HEADERS64* nt = Nt();
        if (!nt) return nullptr;
        size_t imageSize = nt->OptionalHeader.SizeOfImage;
        if (rva >= imageSize || imageSize - rva < minBytes) return nullptr;
        if (mapped) {
            if (size != 0 && (rva >= size || size - rva < minBytes)) return nullptr;
            return base + rva;
        }
        if (rva < nt->OptionalHeader.SizeOfHeaders) {
            return (rva <= size && size - rva >= minBytes) ? (base + rva) : nullptr;
        }
        const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
            size_t va = section->VirtualAddress;
            size_t span = std::max<size_t>(section->Misc.VirtualSize, section->SizeOfRawData);
            if (rva < va || rva >= va + span) continue;
            size_t delta = rva - va;
            if (delta >= section->SizeOfRawData || section->SizeOfRawData - delta < minBytes) return nullptr;
            size_t raw = static_cast<size_t>(section->PointerToRawData) + delta;
            if (raw > size || size - raw < minBytes) return nullptr;
            return base + raw;
        }
        return nullptr;
    }

    const char* CStringAt(size_t rva, size_t maxLen = 260) const {
        const auto* start = reinterpret_cast<const char*>(Ptr(rva, 1));
        if (!start) return nullptr;
        for (size_t i = 0; i < maxLen; ++i) {
            const auto* ch = reinterpret_cast<const char*>(Ptr(rva + i, 1));
            if (!ch) return nullptr;
            if (*ch == '\0') return start;
        }
        return nullptr;
    }
};

inline char LowerAscii(char ch) {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
}

inline bool AsciiEquals(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (*a != *b) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

inline bool AsciiContainsIgnoreCase(const char* haystack, const char* needle) {
    if (!haystack || !needle || !*needle) return false;
    size_t nlen = std::strlen(needle);
    for (const char* p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] && LowerAscii(p[i]) == LowerAscii(needle[i])) ++i;
        if (i == nlen) return true;
    }
    return false;
}

struct ClockImportSlots {
    DWORD timeDateStamp = 0;
    size_t imageSize = 0;
    size_t timeSlotRva = 0;
    size_t dateSlotRva = 0;
    size_t drawSlotRva = 0; // UxTheme.dll ordinal 126 (StartAllBack glow renderer)

    constexpr bool HasTimeAndDate() const {
        return imageSize > 0 && timeSlotRva != 0 && dateSlotRva != 0 && timeSlotRva != dateSlotRva;
    }

    constexpr bool HasStartAllBackSet() const {
        return HasTimeAndDate() && drawSlotRva != 0 &&
               drawSlotRva != timeSlotRva && drawSlotRva != dateSlotRva;
    }
};

inline void ScanImportThunkChain(const PeImage& image, const char* dllName,
                                 size_t lookupRva, size_t iatRva, ClockImportSlots& out) {
    bool isUxTheme = AsciiContainsIgnoreCase(dllName, "uxtheme");
    for (size_t index = 0; index < 16384; ++index) {
        size_t thunkRva = lookupRva + index * sizeof(ULONGLONG);
        size_t slotRva = iatRva + index * sizeof(ULONGLONG);
        const auto* thunkPtr = reinterpret_cast<const ULONGLONG*>(image.Ptr(thunkRva, sizeof(ULONGLONG)));
        if (!thunkPtr || !image.Ptr(slotRva, sizeof(ULONGLONG))) break;
        ULONGLONG thunk = *thunkPtr;
        if (thunk == 0) break;

        if (IMAGE_SNAP_BY_ORDINAL64(thunk)) {
            WORD ordinal = static_cast<WORD>(IMAGE_ORDINAL64(thunk));
            if (isUxTheme && ordinal == 126 && out.drawSlotRva == 0) {
                out.drawSlotRva = slotRva;
            }
        } else {
            size_t hintNameRva = static_cast<size_t>(thunk & 0x7FFFFFFFull);
            const char* funcName = image.CStringAt(hintNameRva + 2, 128);
            if (!funcName) continue;
            if (AsciiEquals(funcName, "GetTimeFormatEx") && out.timeSlotRva == 0) {
                out.timeSlotRva = slotRva;
            } else if (AsciiEquals(funcName, "GetDateFormatEx") && out.dateSlotRva == 0) {
                out.dateSlotRva = slotRva;
            }
        }
    }
}

inline bool ResolveClockImports(const PeImage& image, ClockImportSlots& out) {
    out = {};
    const IMAGE_NT_HEADERS64* nt = image.Nt();
    if (!nt) return false;
    out.timeDateStamp = nt->FileHeader.TimeDateStamp;
    out.imageSize = nt->OptionalHeader.SizeOfImage;

    const auto& importDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (importDir.VirtualAddress != 0 && importDir.Size >= sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        for (size_t offset = 0; offset + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= importDir.Size + 4096;
             offset += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
            const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(
                image.Ptr(importDir.VirtualAddress + offset, sizeof(IMAGE_IMPORT_DESCRIPTOR)));
            if (!desc) break;
            if (desc->OriginalFirstThunk == 0 && desc->Name == 0 && desc->FirstThunk == 0) break;
            const char* dllName = image.CStringAt(desc->Name, 260);
            if (!dllName || desc->FirstThunk == 0) continue;
            // In memory, FirstThunk is overwritten with resolved addresses, so OriginalFirstThunk
            // MUST be used when present to read import names/ordinals.
            size_t lookupRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk;
            ScanImportThunkChain(image, dllName, lookupRva, desc->FirstThunk, out);
        }
    }

    if (!out.HasTimeAndDate()) {
        const auto& delayDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
        if (delayDir.VirtualAddress != 0 && delayDir.Size >= sizeof(PeDelayImportDescriptor)) {
            for (size_t offset = 0; offset + sizeof(PeDelayImportDescriptor) <= delayDir.Size + 4096;
                 offset += sizeof(PeDelayImportDescriptor)) {
                const auto* desc = reinterpret_cast<const PeDelayImportDescriptor*>(
                    image.Ptr(delayDir.VirtualAddress + offset, sizeof(PeDelayImportDescriptor)));
                if (!desc) break;
                if (desc->dllNameRva == 0 && desc->iatRva == 0 && desc->intRva == 0) break;
                const char* dllName = image.CStringAt(desc->dllNameRva, 260);
                if (!dllName || desc->iatRva == 0 || desc->intRva == 0) continue;
                ScanImportThunkChain(image, dllName, desc->intRva, desc->iatRva, out);
            }
        }
    }

    return out.HasTimeAndDate();
}

inline bool ResolveLoadedModuleImports(const BYTE* moduleBase, ClockImportSlots& out) {
    return ResolveClockImports(PeImage{moduleBase, 0, true}, out);
}

inline bool ResolveFileImports(const BYTE* fileBytes, size_t fileSize, ClockImportSlots& out) {
    return ResolveClockImports(PeImage{fileBytes, fileSize, false}, out);
}
