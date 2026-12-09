#include "SplitCountdown.h"
#include "FourPlayersRace.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cmath>

bool SplitHudResourcesReady();

namespace {
PadLog hudLog;
constexpr const char* quadrantNames[] = {
    "4PHudP01.fng", "4PHudP02.fng", "4PHudP03.fng", "4PHudP04.fng"
};

float HudColumnCenter(int seat, float scale) {
    return (seat & 1 ? 0.5f : -0.5f) / scale;
}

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
    const float delta = HudColumnCenter(seat, scale) - ((seat & 1) ? 160.f : -160.f);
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

bool __cdecl SetQuadrantRpmWidth(const BYTE* gauge, float left, float rpm, float redline, float* width) {
    if (!FourPlayersActive()) return false;
    const auto package = *reinterpret_cast<const char* const*>(gauge + 8);
    for (int seat = 0; seat < 4; ++seat) {
        if (!package || std::strcmp(package, quadrantNames[seat])) continue;
        const float scale = **reinterpret_cast<const float* const*>(0x40BF09);
        if (!std::isfinite(scale) || scale <= 0) return false;
        const float center = HudColumnCenter(seat, scale);
        // Stock redline X is 251. The end cap of the authored gauge is at 280.
        const float redlineWidth = center + 251.f * 0.5f - left;
        const float maxWidth = center + 280.f * 0.5f - left;
        const float fill = redline > 0.f ? redlineWidth * (rpm / redline) : 0.f;
        *width = (std::max)(0.f, (std::min)(fill, maxWidth));
        return true;
    }
    return false;
}

// EBX is the gauge controller. EDI points to the car's RPM limits.
__declspec(naked) void QuadrantRpmWidth() {
    __asm {
        pushad
        lea eax, [esp+20h]
        lea ecx, [eax+10h]
        push ecx
        push [edi+4]
        push [eax+0Ch]
        push [eax+14h]
        push ebx
        call SetQuadrantRpmWidth
        add esp, 20
        test al, al
        popad
        jz stock
        push 04A10C1h
        ret
    stock:
        fld dword ptr ds:[006CCD2Ch]
        push 04A109Dh
        ret
    }
}

// Drag uses a separate gauge update with the same width calculation.
// EBP is the gauge controller here and [esp+48h] holds the displayed RPM.
__declspec(naked) void QuadrantDragRpmWidth() {
    __asm {
        pushad
        lea eax, [esp+20h]
        lea ecx, [eax+14h]
        push ecx
        push [edi+4]
        push [eax+48h]
        push [eax+18h]
        push ebp
        call SetQuadrantRpmWidth
        add esp, 20
        test al, al
        popad
        jz stock
        push 04A4C16h
        ret
    stock:
        fld dword ptr ds:[006CCD2Ch]
        push 04A4BF2h
        ret
    }
}

void __cdecl DrawLocalMapMarkers(BYTE* map, void* view, void* transform, void* sprites, int heading) {
    const auto mode = *reinterpret_cast<const int*>(map + 0xC4);
    const auto settings = reinterpret_cast<const BYTE*>(0x737874 + mode * 0x3C);
    const float size = *reinterpret_cast<const float*>(settings);
    const bool rotate = settings[0x0E] != 0;
    const float scale = *reinterpret_cast<const float*>(map + (rotate ? 0x80 : 0x7C));
    const BYTE* ownCar = nullptr;
    const BYTE* cars[4]{};
    int leaderRank = 128;
    for (int seat = 0; seat < 4; ++seat) {
        const auto player = static_cast<const BYTE*>(FourPlayerAt(seat));
        const auto car = player ? *reinterpret_cast<const BYTE* const*>(player + 4) : nullptr;
        if (!car || !car[0x4D0] || !car[0x8A9]) continue;
        cars[seat] = car;
        if (*reinterpret_cast<const BYTE* const*>(player + 0x534) == map) ownCar = car;
        const auto standing = *reinterpret_cast<const signed char* const*>(car + 0x1C);
        leaderRank = (std::min)(leaderRank, static_cast<int>(standing[0x0A]));
    }
    using DrawMarker = void (__stdcall*)(BYTE*, void*, const BYTE*, void*, int, void*,
                                          const char*, int, float, int, float, float);
    const auto draw = reinterpret_cast<DrawMarker>(0x58F640);
    // Draw the focused car last so it remains visible on a crowded starting grid.
    for (bool focused : {false, true}) {
        for (const auto car : cars) {
            if (!car || (car == ownCar) != focused) continue;
            const auto standing = *reinterpret_cast<const signed char* const*>(car + 0x1C);
            const int type = focused ? 3 : (standing[0x0A] == leaderRank ? 1 : 2);
            const auto model = *reinterpret_cast<const BYTE* const*>(car + 0x0C);
            const auto symbol = reinterpret_cast<const char*>(focused ? 0x7313E9 :
                (*reinterpret_cast<const int*>(model + 0xC54) == 1 ? 0x7313DA :
                (type == 1 ? 0x7313D4 : 0x7313D7)));
            int angle = 0;
            if (rotate) {
                const auto camera = *reinterpret_cast<const BYTE* const*>(map + 0xA4);
                angle = 0x4000 + static_cast<WORD>(*reinterpret_cast<const WORD*>(camera + 0x98) -
                            *reinterpret_cast<const WORD*>(car + 0x3B4)) - heading;
            }
            draw(map, view, car + 0x60, transform, heading, sprites, symbol, type, scale, angle, size, size);
        }
    }
}

// The native minimap has separate paths for one and two local racers.
// Reuse its marker renderer with the expanded player table for three/four.
__declspec(naked) void LocalMapMarkers() {
    __asm {
        cmp ecx, 2
        je twoPlayers
        cmp ecx, 3
        je expanded
        cmp ecx, 4
        jne afterLocals
    expanded:
        pushad
        lea eax, [esp+20h]
        push ebx
        lea ecx, [eax+40h]
        push ecx
        lea ecx, [eax+28h]
        push ecx
        push [ebp+8]
        push esi
        call DrawLocalMapMarkers
        add esp, 20
        popad
        mov eax, ds:[007361F8h]
    afterLocals:
        push 058EE82h
        ret
    twoPlayers:
        push 058ECA4h
        ret
    }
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

int __cdecl DriftGap(const BYTE* player) {
    const auto scoreRecord = reinterpret_cast<const BYTE* (__cdecl*)(int)>(0x43EA50);
    const auto scoreOf = [scoreRecord](const BYTE* racer) {
        const auto car = *reinterpret_cast<const BYTE* const*>(racer + 4);
        const auto record = car ? scoreRecord(*reinterpret_cast<const short*>(car + 0x0A)) : nullptr;
        return record ? static_cast<int>(*reinterpret_cast<const float*>(record + 0x10)) : 0;
    };

    // Ahead of the field, show the margin over second place. Otherwise show
    // the deficit to the leader. In either case compare with the best rival.
    int bestRival = 0;
    for (int seat = 0; seat < 4; ++seat) {
        const auto rival = static_cast<const BYTE*>(FourPlayerAt(seat));
        if (rival && rival != player) bestRival = (std::max)(bestRival, scoreOf(rival));
    }
    return scoreOf(player) - bestRival;
}

// EBX is the player and ECX carries the signed score to the native formatter.
__declspec(naked) void HudDriftGap() {
    __asm {
        cmp byte ptr ds:[0078A345h], 0
        je stock
        call FourPlayersActive
        test al, al
        jz stock
        push ebx
        call DriftGap
        add esp, 4
        mov ecx, eax
        push 04A2E36h
        ret
    stock:
        mov eax, ds:[0078A410h]
        push 04A2DF7h
        ret
    }
}

int __cdecl RaceGap(const BYTE* player) {
    const auto race = *reinterpret_cast<const BYTE* const*>(0x73619C);
    if (!race || *reinterpret_cast<const int*>(race + 0x24) < 2) return 0;
    const auto car = *reinterpret_cast<const BYTE* const*>(player + 4);
    if (!car) return 0;
    const auto current = *reinterpret_cast<const BYTE* const*>(car + 0x1C);
    const auto standings = reinterpret_cast<const BYTE* const*>(race + 0x520);
    // The native gap indicator compares the leader with second place and
    // every other racer with the leader. These standings include all seats.
    const auto rival = standings[current == standings[0] ? 1 : 0];
    if (!current || !rival || rival == current) return 0;

    int ticks = 0;
    __asm {
        push rival
        push current
        lea eax, ticks
        push eax
        mov ebx, race
        mov eax, 04353E0h
        call eax
    }
    return ticks;
}

// EBX is the player and [esp+0x0C] is the native formatter's gap in ticks.
__declspec(naked) void HudRaceGap() {
    __asm {
        call FourPlayersActive
        test al, al
        jz stock
        push ebx
        call RaceGap
        add esp, 4
        mov [esp+0Ch], eax
        push 04A2E99h
        ret
    stock:
        mov eax, ds:[007361B4h]
        push 04A2E55h
        ret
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
    auto rpm = reinterpret_cast<BYTE*>(0x4A1097);
    auto dragRpm = reinterpret_cast<BYTE*>(0x4A4BEC);
    auto markers = reinterpret_cast<BYTE*>(0x58EC9B);
    auto gap = reinterpret_cast<BYTE*>(0x4A2E50);
    auto driftGap = reinterpret_cast<BYTE*>(0x4A2DF2);
    const BYTE originalRpm[] = {0xD9, 0x05, 0x2C, 0xCD, 0x6C, 0x00};
    const BYTE originalMarkers[] = {0x83, 0xF9, 0x02, 0x0F, 0x85, 0xDE, 0x01, 0x00, 0x00};
    if (std::memcmp(rpm, originalRpm, sizeof originalRpm) ||
        std::memcmp(dragRpm, originalRpm, sizeof originalRpm) ||
        std::memcmp(markers, originalMarkers, sizeof originalMarkers)) {
        log("Four-player HUD: incompatible gauge or minimap renderer");
        return false;
    }
    const BYTE originalGap[] = {0xA1, 0xB4, 0x61, 0x73, 0x00};
    const BYTE originalDriftGap[] = {0xA1, 0x10, 0xA4, 0x78, 0x00};
    if (std::memcmp(gap, originalGap, sizeof originalGap) ||
        std::memcmp(driftGap, originalDriftGap, sizeof originalDriftGap)) {
        log("Four-player HUD: incompatible race gap calculation");
        return false;
    }
    struct PatchRange { BYTE* address; size_t size; DWORD protection; };
    PatchRange ranges[] = {{page, 0x1000}, {name, sizeof originalName}, {overlay, 5},
                           {rpm, sizeof originalRpm}, {dragRpm, sizeof originalRpm},
                           {markers, sizeof originalMarkers},
                           {gap, sizeof originalGap}, {driftGap, sizeof originalDriftGap}};
    size_t writable = 0;
    for (auto& range : ranges) {
        if (!VirtualProtect(range.address, range.size, PAGE_EXECUTE_READWRITE, &range.protection)) break;
        ++writable;
    }
    if (writable == std::size(ranges)) {
        const auto branch = [](BYTE* site, size_t size, BYTE opcode, uintptr_t target) {
            const uint32_t displacement = target - reinterpret_cast<uintptr_t>(site + 5);
            site[0] = opcode;
            std::memcpy(site + 1, &displacement, sizeof displacement);
            std::memset(site + 5, 0x90, size - 5);
        };
        for (auto call : calls)
            branch(reinterpret_cast<BYTE*>(call), 5, 0xE8, reinterpret_cast<uintptr_t>(ConstructHud));
        branch(name, sizeof originalName, 0xE8, reinterpret_cast<uintptr_t>(HudRacerName));
        branch(overlay, 5, 0xE8, reinterpret_cast<uintptr_t>(DrawHudAndExtraMaps));
        branch(rpm, sizeof originalRpm, 0xE9, reinterpret_cast<uintptr_t>(QuadrantRpmWidth));
        branch(dragRpm, sizeof originalRpm, 0xE9, reinterpret_cast<uintptr_t>(QuadrantDragRpmWidth));
        branch(markers, sizeof originalMarkers, 0xE9, reinterpret_cast<uintptr_t>(LocalMapMarkers));
        branch(gap, sizeof originalGap, 0xE9, reinterpret_cast<uintptr_t>(HudRaceGap));
        branch(driftGap, sizeof originalDriftGap, 0xE9, reinterpret_cast<uintptr_t>(HudDriftGap));
        for (const auto& range : ranges)
            FlushInstructionCache(GetCurrentProcess(), range.address, range.size);
        hudLog = log;
    }
    const bool installed = writable == std::size(ranges);
    DWORD ignored;
    while (writable) {
        const auto& range = ranges[--writable];
        VirtualProtect(range.address, range.size, range.protection, &ignored);
    }
    return installed;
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
