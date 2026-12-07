#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <limits>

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

inline void* LookupBodyPaint(DWORD hash) {
    void* result;
    __asm {
        push -1
        push 0
        push hash
        push 30
        push 0
        mov eax, 0073AD40h
        mov ecx, 0057CE10h
        call ecx
        mov result, eax
    }
    return result;
}

using PaintColor = std::array<int, 3>;

inline bool ReadPaintColor(const void* paint, PaintColor& color) {
    if (!paint) return false;
    struct Attribute { DWORD name; int value; };
    constexpr DWORD channels[] = {0xD99A, 0x2DDC8F0, 0x136707}; // RED, GREEN, BLUE
    const auto part = static_cast<const BYTE*>(paint);
    const auto attributes = *reinterpret_cast<const Attribute* const*>(part + 0x14);
    if (!attributes) return false;
    const int count = *reinterpret_cast<const short*>(part + 0x1C);
    unsigned found = 0;
    for (int i = 0; i < count; ++i) {
        for (unsigned channel = 0; channel < color.size(); ++channel) {
            if (attributes[i].name != channels[channel]) continue;
            color[channel] = std::clamp(attributes[i].value, 0, 255);
            found |= 1u << channel;
        }
    }
    return found == 7;
}

inline void* ContrastingStockPaint(const void* nativePaint, const void* playerOne,
                                   const void* playerTwo, const void* playerThree) {
    std::array<PaintColor, 4> references;
    size_t count = 0;
    for (const void* paint : {nativePaint, playerOne, playerTwo, playerThree}) {
        if (ReadPaintColor(paint, references[count])) ++count;
    }
    if (!count) return nullptr;

    // Use the colorful factory gloss shades (blue, yellow, red, orange,
    // dark blue and green). In night races grey and black are hard to tell
    // apart even when their recorded RGB values differ.
    constexpr char prefix[] = "GLOSS_L1_COLOR";
    DWORD prefixHash = 0xFFFFFFFFu;
    for (const char* ch = prefix; *ch; ++ch) prefixHash = prefixHash * 33u + *ch;
    void* best = nullptr;
    int bestDistance = 0;
    for (const unsigned shade : {3u, 4u, 5u, 8u, 9u, 10u}) {
        const DWORD hash = (prefixHash * 33u + '0' + shade / 10) * 33u + '0' + shade % 10;
        auto candidate = LookupBodyPaint(hash);
        PaintColor color;
        if (!ReadPaintColor(candidate, color)) continue;
        // Maximize the distance to the closest reference so the new paint
        // remains distinct from the other cars and from this model's default.
        int closest = (std::numeric_limits<int>::max)();
        for (size_t i = 0; i < count; ++i) {
            const int red = color[0] - references[i][0];
            const int green = color[1] - references[i][1];
            const int blue = color[2] - references[i][2];
            closest = (std::min)(closest, red * red + green * green + blue * blue);
        }
        if (closest > bestDistance) {
            best = candidate;
            bestDistance = closest;
        }
    }
    return best;
}
