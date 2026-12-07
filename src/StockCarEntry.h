#pragma once
#include <windows.h>
#include <cstring>
#include "StockCarPaint.h"

// The native selector builds the CUSTOMIZABLE rows from per-profile records.
// Their keys survive tuning, so compare the backing record to a fresh factory
// record before the selector's player-specific paint reaches the preview.
inline bool IsStockCarEntry(const BYTE* row, int port) {
    if (!row || port < 0 || port > 1) return false;
    const int model = *reinterpret_cast<const int*>(row + 0x10);
    const BYTE* models = *reinterpret_cast<const BYTE* const*>(0x734588);
    if (!models || model < 0 || model >= 35) return false;
    using Hash = DWORD (__cdecl*)(const char*, ...);
    const DWORD key = *reinterpret_cast<const DWORD*>(row + 0x738);
    if (key != reinterpret_cast<Hash>(0x4F42F0)("CUSTOMIZABLE_%s", models + model * 0xC90))
        return false;

    const BYTE* profile = reinterpret_cast<const BYTE*>(0x758C28 + port * 0xF944);
    const int count = *reinterpret_cast<const int*>(profile + 0x61D8);
    if (count < 1 || count > 20) return false;
    for (int i = 0; i < count; ++i) {
        const BYTE* record = profile + 0x2038 + i * 0x348;
        if (*reinterpret_cast<const DWORD*>(record + 0x344) != key) continue;
        if (*reinterpret_cast<const DWORD*>(record) != 1) return false;
        BYTE factory[0x348]{};
        MakeStockRecord(factory, model, key);
        // Model hash and finish, then every installed part and upgrade.
        // Bytes +0x0D..0x0F are padding and +4 is the storage slot ID.
        return std::memcmp(record + 8, factory + 8, 5) == 0 &&
               std::memcmp(record + 0x10, factory + 0x10, 0x338 - 0x10) == 0;
    }
    return false;
}
