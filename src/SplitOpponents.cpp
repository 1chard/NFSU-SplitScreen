#include "SplitRace.h"
#include "SplitMenu.h"
#include "FourPlayersRace.h"
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {
constexpr int gridCapacity = 4;
constexpr int raceEntrySize = 0x750;
constexpr unsigned left = 0x9120409E, right = 0xB5971BF1;
using ChangeOption = void (__thiscall*)(BYTE*, unsigned);
PadLog logger;

struct RaceOptions {
    unsigned opponentRow;
    int opponents;
};
RaceOptions circuit{3, 0}, sprint{2, 0}, drag{2, 0};

RaceOptions* SplitOptions() {
    if (*reinterpret_cast<const int*>(0x777B4C) != 4) return nullptr;
    switch (*reinterpret_cast<const int*>(0x777CC8)) {
    case 0: return &circuit;
    case 1: return &sprint;
    case 5: return &drag;
    default: return nullptr;
    }
}

int OpponentLimit() {
    return gridCapacity - static_cast<int>(SelectedSplitPlayers());
}

int ChosenOpponents(const RaceOptions& options) {
    return (std::min)(options.opponents, OpponentLimit());
}

void ShowOptionRow(BYTE* screen, unsigned row, ChangeOption change) {
    __asm {
        mov ebx, screen
        push row
        mov eax, 004B8D50h
        call eax
    }
    reinterpret_cast<ChangeOption*>(screen + 0x60)[row - 1] = change;
}

void SetOptionText(const char* package, const char* object, const char* value) {
    static const char format[] = "%s";
    __asm {
        mov eax, package
        mov edx, object
        push value
        push offset format
        mov ecx, 004F67F0h
        call ecx
        add esp, 8
    }
}

void DrawOpponents(BYTE* screen, const RaceOptions& options) {
    char object[24];
    const char* const values[] = {"0", "1", "2"};
    sprintf_s(object, "Option%uData", options.opponentRow);
    SetOptionText(*reinterpret_cast<const char**>(screen + 0x0C), object, values[ChosenOpponents(options)]);
}

void __fastcall ChangeOpponents(BYTE* screen, void*, unsigned message) {
    auto* options = SplitOptions();
    const int limit = OpponentLimit();
    if (!options || !limit || (message != left && message != right)) return;
    options->opponents = (ChosenOpponents(*options) + (message == right ? 1 : limit)) % (limit + 1);
    DrawOpponents(screen, *options);
}

void __cdecl AddOpponentOptions(BYTE* screen) {
    auto* options = SplitOptions();
    if (!options) return;
    const unsigned row = options->opponentRow;
    ShowOptionRow(screen, row, reinterpret_cast<ChangeOption>(&ChangeOpponents));
    char object[24];
    sprintf_s(object, "Option%uTextString", row);
    SetOptionText(*reinterpret_cast<const char**>(screen + 0x0C), object, "Opponents:");
    DrawOpponents(screen, *options);
    if (!OpponentLimit()) return;

    // Use the Quick Race difficulty callback and the active race's native settings.
    const unsigned difficultyRow = row + 1;
    ShowOptionRow(screen, difficultyRow, reinterpret_cast<ChangeOption>(0x4B86F0));
    *reinterpret_cast<unsigned*>(screen + 0xA0) = difficultyRow;
    reinterpret_cast<void (__thiscall*)(BYTE*)>(0x4B84A0)(screen);
}

__declspec(naked) void OptionsReady() {
    __asm {
        mov eax, [esp+60h]
        pushad
        push eax
        call AddOpponentOptions
        add esp, 4
        popad
        add eax, 50h
        push 004B8A2Eh
        ret
    }
}

int __cdecl OpponentCount(int stock) {
    if (*reinterpret_cast<const int*>(0x78A320) == 2) {
        if (const auto* options = SplitOptions()) return ChosenOpponents(*options);
    }
    return stock;
}

__declspec(naked) void SetOpponentCount() {
    __asm {
        pushfd
        pushad
        push 0
        call OpponentCount
        add esp, 4
        mov ds:[0078A324h], eax
        popad
        popfd
        ret
    }
}

__declspec(naked) void SetDragOpponentCount() {
    __asm {
        pushfd
        pushad
        push ecx
        call OpponentCount
        add esp, 4
        mov ds:[0078A324h], eax
        popad
        popfd
        ret
    }
}

int RacePosition(const BYTE* player) {
    const auto* car = player ? *reinterpret_cast<const BYTE* const*>(player + 4) : nullptr;
    const auto* racer = car ? *reinterpret_cast<const BYTE* const*>(car + 0x1C) : nullptr;
    const int position = racer ? static_cast<int8_t>(racer[0xA]) : 0;
    return position > 0 ? position : gridCapacity + 1;
}

const BYTE* __cdecl OpponentPaceLeader(const BYTE* leader) {
    if (!SplitOptions() || *reinterpret_cast<const int*>(0x78A324) <= 0) return nullptr;
    if (!FourPlayersActive()) return leader;

    int best = RacePosition(leader);
    for (unsigned seat = 2; seat < SelectedSplitPlayers(); ++seat) {
        const auto* player = static_cast<const BYTE*>(FourPlayerAt(seat));
        const int place = RacePosition(player);
        if (place < best) {
            leader = player;
            best = place;
        }
    }
    return leader;
}

// ECX holds the leader of the first pair. Extend that comparison to the
// extra seats and suppress the branch that selects the trailing human.
__declspec(naked) void KeepOpponentsWithLeader() {
    __asm {
        pushfd
        pushad
        push ecx
        call OpponentPaceLeader
        add esp, 4
        test eax, eax
        jz stock
        mov [esp+18h], eax
        mov dword ptr [esp+1Ch], 7FFFFFFFh
    stock:
        popad
        popfd
        mov edx, ecx
        mov ecx, [esp+14h]
        ret
    }
}

// The game's gain array has two entries. An extra local uses unit gain.
__declspec(naked) void LoadPaceGain() {
    __asm {
        pushfd
        cmp ecx, 2
        jb stock
        cmp dword ptr ds:[00777B4Ch], 4
        jne stock
        fld1
        popfd
        ret
    stock:
        fld dword ptr [ecx*4+0078A404h]
        popfd
        ret
    }
}

void __cdecl FinishOpponentGrid() {
    const auto* options = SplitOptions();
    if (!options || *reinterpret_cast<const int*>(0x78A320) != 2) return;
    const int opponents = *reinterpret_cast<const int*>(0x78A324);
    if (opponents < 1 || opponents > OpponentLimit()) return;

    auto* entries = *reinterpret_cast<BYTE**>(0x78A418);
    const int total = static_cast<int>(SelectedSplitPlayers()) + opponents;
    if (!entries || *reinterpret_cast<const int*>(0x78A41C) < total) return;
    const auto hash = reinterpret_cast<unsigned (__cdecl*)(const char*, ...)>(0x4F42F0);

    // The two-player shuffle can reuse a grid position. Preserve the valid
    // positions and give any overlapping entries the unoccupied positions.
    unsigned occupied = 0;
    for (int i = 0; i < total; ++i) {
        BYTE* entry = entries + i * raceEntrySize;
        const unsigned spot = entry[3];
        if (spot >= 1 && spot <= static_cast<unsigned>(total) && !(occupied & (1u << spot))) {
            occupied |= 1u << spot;
        } else {
            entry[3] = 0;
        }
        if (*reinterpret_cast<const int*>(entry + 4) == 2) {
            // Preset and generated AI rides use different texture setup paths.
            *reinterpret_cast<unsigned*>(entry + 0x454) = hash("DUMMY_SKIN%d", i + 1);
            *reinterpret_cast<unsigned*>(entry + 0x458) = hash("DUMMY_WHEEL%d", i + 1);
        }
    }
    for (int i = 0, spot = 1; i < total; ++i) {
        auto& position = entries[i * raceEntrySize + 3];
        if (position) continue;
        while (occupied & (1u << spot)) ++spot;
        position = static_cast<BYTE>(spot++);
    }
    logger("Split race: prepared %d AI opponents", opponents);
}

__declspec(naked) void GridReady() {
    __asm {
        pushfd
        pushad
        call FinishOpponentGrid
        popad
        popfd
        mov edi, ds:[00777CC8h]
        ret
    }
}

struct Patch {
    uintptr_t address;
    const char* original;
    size_t size;
    BYTE opcode;
    void (*hook)();
};

bool WritePatch(const Patch& patch, bool install) {
    auto* site = reinterpret_cast<BYTE*>(patch.address);
    DWORD old, ignored;
    if (!VirtualProtect(site, patch.size, PAGE_EXECUTE_READWRITE, &old)) return false;
    if (install) {
        const auto displacement = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(patch.hook) - (patch.address + 5));
        site[0] = patch.opcode;
        std::memcpy(site + 1, &displacement, sizeof displacement);
        std::memset(site + 5, 0x90, patch.size - 5);
    } else {
        std::memcpy(site, patch.original, patch.size);
    }
    FlushInstructionCache(GetCurrentProcess(), site, patch.size);
    VirtualProtect(site, patch.size, old, &ignored);
    return true;
}
}

bool InstallSplitOpponents(PadLog log) {
    const Patch patches[] = {
        {0x44BEAC, "\x8B\xD1\x8B\x4C\x24\x10", 6, 0xE8, KeepOpponentsWithLeader},
        {0x44BED9, "\xD9\x04\x8D\x04\xA4\x78\x00", 7, 0xE8, LoadPaceGain},
        {0x4B4A1B, "\xC7\x05\x24\xA3\x78\x00\x00\x00\x00\x00", 10, 0xE8, SetOpponentCount},
        {0x4B4C6B, "\xC7\x05\x24\xA3\x78\x00\x00\x00\x00\x00", 10, 0xE8, SetOpponentCount},
        {0x4B5600, "\x89\x0D\x24\xA3\x78\x00", 6, 0xE8, SetDragOpponentCount},
        {0x4B5C61, "\x8B\x3D\xC8\x7C\x77\x00", 6, 0xE8, GridReady},
        {0x4B8A27, "\x8B\x44\x24\x60\x83\xC0\x50", 7, 0xE9, OptionsReady},
    };
    for (const auto& patch : patches) {
        if (std::memcmp(reinterpret_cast<const void*>(patch.address), patch.original, patch.size)) {
            log("Split race: incompatible opponent hook at %08X", patch.address);
            return false;
        }
    }
    logger = log;
    size_t installed = 0;
    for (const auto& patch : patches) {
        if (!WritePatch(patch, true)) {
            while (installed) WritePatch(patches[--installed], false);
            return false;
        }
        ++installed;
    }
    return true;
}
