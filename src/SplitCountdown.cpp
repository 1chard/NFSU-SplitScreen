#include "SplitCountdown.h"
#include "FourPlayersRace.h"
#include <cstdint>
#include <cstring>
#include <cmath>

bool SplitHudResourcesReady();

namespace {
PadLog hudLog;
constexpr const char* quadrantNames[] = {
    "4PHudP01.fng", "4PHudP02.fng", "4PHudP03.fng", "4PHudP04.fng"
};

// Each private HUD is a stored 0x30203 cache entry. X offsets are relative
// to the package start and refer only to the roots' position keys. Keep
// their authored values to handle repeated races without accumulating drift.
void PositionHud(int seat) {
    const char* name = quadrantNames[seat];
    BYTE* entry;
    __asm {
        push 0746104h
        mov eax, name
        mov edx, 04F3F90h
        call edx
        mov entry, eax
    }
    if (!entry) return;
    auto hdr = *reinterpret_cast<const DWORD**>(entry + 0x10);
    auto package = *reinterpret_cast<BYTE**>(entry + 0x0C);
    if (!hdr || !package || hdr[0] != 0x30203 || hdr[1] < 16) return;
    DWORD length = *reinterpret_cast<const DWORD*>(package + 4);
    if (length > hdr[1] - 16) return;
    const BYTE* table = package + 8 + length;
    DWORD bytes = *reinterpret_cast<const DWORD*>(table + 4);
    if (std::memcmp(table, "QPos", 4) || bytes % 8 || bytes > hdr[1] - 16 - length) return;
    const float scale = **reinterpret_cast<const float* const*>(0x40BF09);
    if (!std::isfinite(scale) || scale <= 0) return;
    const float delta = (0.5f / scale - 160.0f) * ((seat & 1) ? 1.f : -1.f);
    for (DWORD i = 0; i < bytes; i += 8) {
        DWORD offset = *reinterpret_cast<const DWORD*>(table + 8 + i);
        float authored = *reinterpret_cast<const float*>(table + 12 + i);
        const bool driftY = (offset & 0x80000000) != 0;
        offset &= 0x7fffffff;
        if (offset <= length + 4) {
            const bool hide = driftY && !*reinterpret_cast<const BYTE*>(0x78A345);
            *reinterpret_cast<float*>(package + offset) = hide ? -8192.f : authored + (driftY ? 0.f : delta);
        }
    }
}

int HudSeat() {
    if (!FourPlayersActive()) return -1;
    int seat = FourPlayerCreatingSeat();
    if (unsigned(seat) < 4 && SplitHudResourcesReady()) PositionHud(seat);
    return seat;
}

void __cdecl DrawHudAndExtraMaps(int first, int second) {
    reinterpret_cast<void(__cdecl*)(int, int)>(0x4F3030)(first, second);
    static unsigned reported;
    if (!FourPlayersActive()) { reported = 0; return; }
    if (!*reinterpret_cast<const int*>(0x6F9228)) return;
    const float scale = **reinterpret_cast<const float* const*>(0x40BF09);
    if (!std::isfinite(scale) || scale <= 0) return;
    unsigned maps = 0;
    for (int seat = 0; seat < 4; ++seat) {
        auto player = static_cast<BYTE*>(FourPlayerAt(seat));
        auto map = player ? *reinterpret_cast<BYTE**>(player + 0x534) : nullptr;
        if (!map || !*reinterpret_cast<int*>(map + 0xBC)) continue;
        auto rect = reinterpret_cast<float*>(map + 0x68);
        // The native map uses absolute 480-line FE coordinates. Keep a small
        // margin inside each player's lower left corner, also for odd widths.
        rect[0] = (seat & 1 ? 1.f / scale : 0.f) + rect[2] + 6.125f;
        rect[1] = (seat < 2 ? 240.f : 480.f) - rect[3] - 6.125f;
        maps |= 1u << seat;
        if (seat < 2) continue; // Stock FE overlay draws both of these next.
        __asm {
            push 0740460h
            mov eax, map
            mov edx, 058E810h
            call edx
        }
    }
    if (maps && maps != reported && hudLog) {
        hudLog("Four-player HUD: active native minimaps mask %X", maps);
        reported = maps;
    }
}

// This leaderboard reader normally indexes a pair of 0xf944-byte profiles.
// The expanded seats already have a display name in the live player object.
__declspec(naked) void HudRacerName() {
    __asm {
        mov eax, [edx+10h]
        cmp eax, 2
        jb profile
        cmp eax, 3
        ja profile
        push edx
        push ecx
        push eax
        call FourPlayersActive
        test al, al
        pop eax
        pop ecx
        pop edx
        jz profile
        lea eax, [edx+34h]
        ret
    profile:
        imul eax, eax, 0F944h
        add eax, 07588C4h
        ret
    }
}

// Native HUD constructor ABI: ESI = allocated object, ECX = package name,
// stack = player index (callee pops). The stock allocation happens in the
// outer player constructor. A missing virtual HUD must release that allocation.
__declspec(naked) void ConstructHud() {
    __asm {
        push ecx
        call HudSeat
        pop ecx
        cmp eax, 3
        ja native
        push eax
        push ecx
        call SplitHudResourcesReady
        test al, al
        pop ecx
        pop eax
        jz missing
        mov ecx, dword ptr [quadrantNames+eax*4]
        mov [esp+4], eax
    native:
        mov eax, 04A8E40h
        jmp eax
    missing:
        cmp eax, 2
        jl native
        push esi
        mov eax, 0671102h
        call eax
        add esp, 4
        xor eax, eax
        ret 4
    }
}
// The HUD mask builder enables 321_Go when there is no crowd starter.
// Two-player races use the text in both HUDs regardless of crowd detail.
int __cdecl CountdownCrowdSetting() {
    if (*reinterpret_cast<const int*>(0x78A320) == 2) return 0;
    return *reinterpret_cast<const int*>(0x700E8C);
}
}

bool InstallFourPlayerHud(PadLog log) {
    const uintptr_t calls[] = {0x42B395, 0x42B3CE};
    for (auto call : calls) {
        int32_t offset;
        std::memcpy(&offset, reinterpret_cast<void*>(call + 1), sizeof offset);
        if (*reinterpret_cast<const BYTE*>(call) != 0xE8 || call + 5 + offset != 0x4A8E40) {
            log("Four-player HUD: incompatible HUD constructor");
            return false;
        }
    }
    // Both calls lie on the same page.
    auto page = reinterpret_cast<BYTE*>(0x42B000);
    auto overlay = reinterpret_cast<BYTE*>(0x409EBA);
    const BYTE callOverlay[] = {0xE8, 0x71, 0x91, 0x0E, 0x00};
    if (std::memcmp(overlay, callOverlay, sizeof callOverlay)) return false;
    auto name = reinterpret_cast<BYTE*>(0x4A3A13);
    const BYTE originalName[] = {0x8B,0x42,0x10,0x69,0xC0,0x44,0xF9,0,0,0x05,0xC4,0x88,0x75,0};
    if (std::memcmp(name, originalName, sizeof originalName)) {
        log("Four-player HUD: incompatible leaderboard name lookup");
        return false;
    }
    DWORD old, oldName, oldOverlay, ignored;
    if (!VirtualProtect(page, 0x1000, PAGE_EXECUTE_READWRITE, &old)) return false;
    if (!VirtualProtect(name, sizeof originalName, PAGE_EXECUTE_READWRITE, &oldName)) {
        VirtualProtect(page, 0x1000, old, &ignored);
        return false;
    }
    if (!VirtualProtect(overlay, 5, PAGE_EXECUTE_READWRITE, &oldOverlay)) {
        VirtualProtect(name, sizeof originalName, oldName, &ignored);
        VirtualProtect(page, 0x1000, old, &ignored);
        return false;
    }
    for (auto call : calls) {
        const uint32_t offset = reinterpret_cast<uintptr_t>(ConstructHud) - call - 5;
        std::memcpy(reinterpret_cast<void*>(call + 1), &offset, sizeof offset);
    }
    const uint32_t relative = reinterpret_cast<uintptr_t>(HudRacerName) -
                              reinterpret_cast<uintptr_t>(name + 5);
    name[0] = 0xE8;
    std::memcpy(name + 1, &relative, sizeof relative);
    std::memset(name + 5, 0x90, sizeof originalName - 5);
    FlushInstructionCache(GetCurrentProcess(), name, sizeof originalName);
    VirtualProtect(name, sizeof originalName, oldName, &ignored);
    const uint32_t overlayOffset = reinterpret_cast<uintptr_t>(DrawHudAndExtraMaps) -
                                   reinterpret_cast<uintptr_t>(overlay + 5);
    std::memcpy(overlay + 1, &overlayOffset, 4);
    FlushInstructionCache(GetCurrentProcess(), overlay, 5);
    VirtualProtect(overlay, 5, oldOverlay, &ignored);
    FlushInstructionCache(GetCurrentProcess(), page, 0x1000);
    VirtualProtect(page, 0x1000, old, &ignored);
    hudLog = log;
    return true;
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
