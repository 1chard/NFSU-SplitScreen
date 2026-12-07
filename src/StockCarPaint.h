#pragma once
#include <windows.h>

// The original constructor expects destination, model and key in EBX, ECX
// and EAX respectively. Preserve the caller's nonvolatile EBX.
__declspec(naked) inline void __cdecl MakeStockRecord(void*, int, DWORD) {
    __asm {
        push ebx
        mov ebx, [esp + 8]
        mov ecx, [esp + 12]
        mov eax, [esp + 16]
        mov edx, 004ACB90h
        call edx
        pop ebx
        ret
    }
}

inline DWORD StockCarPaintHash(int model, int port) {
    if (model < 0 || model >= 35 || port < 0 || port > 1) return 0;
    const BYTE* models = *reinterpret_cast<const BYTE* const*>(0x734588);
    if (!models) return 0;
    const DWORD factory = *reinterpret_cast<const DWORD*>(models + model * 0xC90 + 0xC5C);
    if (!factory) return 0;

    // Reproduce the second selector's paint choice on a temporary stock record.
    DWORD record[0x348 / sizeof(DWORD)]{};
    MakeStockRecord(record, model, 0);
    using SelectAlternate = void (__stdcall*)(void*);
    reinterpret_cast<SelectAlternate>(0x4AC820)(record);
    const DWORD second = record[0x178 / sizeof(DWORD)];
    // The playable cars use the GLOSS_L1_COLOR series for factory finishes.
    constexpr char prefix[] = "GLOSS_L1_COLOR";
    DWORD prefixHash = 0xFFFFFFFFu;
    for (const char* ch = prefix; *ch; ++ch) prefixHash = prefixHash * 33u + *ch;
    const unsigned start = (model + factory % 9u) % 9u;
    for (unsigned i = 0; i < 9; ++i) {
        const unsigned color = 2 + (start + i * 4) % 9;
        const DWORD candidate = (prefixHash * 33u + '0' + color / 10) * 33u + '0' + color % 10;
        if (candidate == factory || candidate == second) continue;
        if (port-- == 0) return candidate;
    }
    return 0;
}
