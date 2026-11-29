#include "SplitCountdown.h"
#include <cstdint>
#include <cstring>

namespace {
// The HUD mask builder enables 321_Go when there is no crowd starter.
// Two-player races use the text in both HUDs regardless of crowd detail.
int __cdecl CountdownCrowdSetting() {
    if (*reinterpret_cast<const int*>(0x78A320) == 2) return 0;
    return *reinterpret_cast<const int*>(0x700E8C);
}
}

bool InstallSplitCountdown(PadLog log) {
    auto site = reinterpret_cast<BYTE*>(0x42EB7D);
    const BYTE original[] = {0xA1, 0x8C, 0x0E, 0x70, 0x00, 0x85, 0xC0, 0x75, 0x06};
    if (std::memcmp(site, original, sizeof original) != 0) {
        log("Split countdown: incompatible HUD visibility logic");
        return false;
    }
    DWORD protection, ignored;
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &protection)) return false;
    auto relative = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&CountdownCrowdSetting) -
                                          reinterpret_cast<uintptr_t>(site + 5));
    site[0] = 0xE8;
    std::memcpy(site + 1, &relative, sizeof relative);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    VirtualProtect(site, 5, protection, &ignored);
    return true;
}
