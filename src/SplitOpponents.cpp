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
constexpr int quickRace = 2, splitScreen = 4;
constexpr int raceEntrySize = 0x750;
constexpr unsigned left = 0x9120409E, right = 0xB5971BF1;
using ChangeOption = void (__thiscall*)(BYTE*, unsigned);
PadLog logger;

struct RaceOptions {
    unsigned opponentRow;
    int opponents;
    int minimum = 0;
};
RaceOptions circuit{3, 0}, sprint{2, 0}, drag{2, 0};
RaceOptions quickCircuit{5, 3}, quickSprint{4, 3}, quickKnockout{4, 3, 1},
    quickDrag{3, 3}, quickDrift{3, 3};

bool InQuickRace() {
    return *reinterpret_cast<const int*>(0x777B4C) == quickRace;
}

RaceOptions* QuickOptions() {
    if (!InQuickRace()) return nullptr;
    switch (*reinterpret_cast<const int*>(0x777CC8)) {
    case 0: return &quickCircuit;
    case 1: return &quickSprint;
    case 2: return &quickKnockout;
    case 5: return &quickDrag;
    case 6: return &quickDrift;
    default: return nullptr;
    }
}

RaceOptions* SplitOptions() {
    if (*reinterpret_cast<const int*>(0x777B4C) != splitScreen) return nullptr;
    switch (*reinterpret_cast<const int*>(0x777CC8)) {
    case 0: return &circuit;
    case 1: return &sprint;
    case 5: return &drag;
    default: return nullptr;
    }
}

RaceOptions* MenuOptions() {
    return InQuickRace() ? QuickOptions() : SplitOptions();
}

int OpponentLimit() {
    return gridCapacity - (InQuickRace() ? 1 : static_cast<int>(SelectedSplitPlayers()));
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

BYTE* OptionPackage(const char* name) {
    BYTE* package;
    __asm {
        mov eax, name
        mov edx, 004F65D0h
        call edx
        mov package, eax
    }
    return package;
}

BYTE* FindOptionObject(BYTE* package, unsigned hash) {
    if (!package) return nullptr;
    BYTE* object;
    __asm {
        mov edx, package
        mov ecx, hash
        mov eax, 004FFB70h
        call eax
        mov object, eax
    }
    return object;
}

BYTE* OptionState(const BYTE* object) {
    return object ? *reinterpret_cast<BYTE* const*>(object + 0x2C) : nullptr;
}

constexpr int circuitRows = 5;
// FEng object hashes are computed from uppercase names.
constexpr const char* rowObjects[] = {
    "OPTION%uTEXTSTRING", "OPTION%uDATA", "OPTION%u_ARROW_L", "OPTION%u_ARROW_R",
    "OPTION%u_ARROW_L_BUTTON", "OPTION%u_ARROW_R_BUTTON", "OPTION%uTEXT",
    "HIGHLIGHTBACK%u", "HIGHLIGHT%u",
};
constexpr auto rowObjectCount = sizeof(rowObjects) / sizeof(*rowObjects);

struct RowPlacement {
    BYTE* object;
    float originalY;
    float y;
};
struct {
    BYTE* owner;
    BYTE* package;
    RowPlacement rows[circuitRows][rowObjectCount];
} circuitLayout;

void MoveOption(BYTE* object, float y, const float* x = nullptr) {
    auto* state = OptionState(object);
    if (!state) return;
    auto* position = reinterpret_cast<float*>(state + 0x1C);
    if (position[1] == y && (!x || position[0] == *x)) return;
    if (x) position[0] = *x;
    position[1] = y;
    *reinterpret_cast<unsigned*>(object + 0x1C) |= 0x400000;
}

void ApplyCircuitLayout() {
    for (int row = 0; row < circuitRows; ++row) {
        for (size_t column = 0; column < rowObjectCount; ++column) {
            const auto& item = circuitLayout.rows[row][column];
            const auto* reference = row == circuitRows - 1 && column < 2
                ? OptionState(circuitLayout.rows[row - 1][column].object) : nullptr;
            const auto* x = reference ? reinterpret_cast<const float*>(reference + 0x1C) : nullptr;
            MoveOption(item.object, item.y, x);
        }
    }
}

void OpenCircuitLayout(BYTE* screen, const char* name) {
    auto* package = OptionPackage(name);
    const auto* first = OptionState(FindOptionObject(package, 0x87595C3E)); // Option1_Arrow_L
    const auto* accept = OptionState(FindOptionObject(package, 0x203C4AD7)); // Accept highlight
    if (!first || !accept) return;
    const float top = *reinterpret_cast<const float*>(first + 0x20);
    const float spacing = (*reinterpret_cast<const float*>(accept + 0x20) - top) / circuitRows;

    circuitLayout.owner = screen;
    circuitLayout.package = package;
    // Native arrow centers in the PC package. Preserve sub-row offsets for
    // the hitboxes and arrow effects while distributing the visible rows.
    constexpr float stockCenters[] = {-27.0f, 12.0f, 55.0f, 97.0f, 131.0f};
    const auto hash = reinterpret_cast<unsigned (__cdecl*)(const char*, ...)>(0x4F42F0);
    for (int row = 0; row < circuitRows; ++row) {
        const float center = top + row * spacing;
        for (size_t column = 0; column < rowObjectCount; ++column) {
            auto* object = FindOptionObject(package, hash(rowObjects[column], static_cast<unsigned>(row + 1)));
            const auto* state = OptionState(object);
            if (!state) continue;
            const float originalY = *reinterpret_cast<const float*>(state + 0x20);
            const float y = column < 2 ? center - 12.0f : center + originalY - stockCenters[row];
            circuitLayout.rows[row][column] = {object, originalY, y};
        }
    }

    // The fifth row's native text is transparent and uses vertical centering.
    for (size_t column = 0; column < 2; ++column) {
        const auto* source = circuitLayout.rows[3][column].object;
        auto* target = circuitLayout.rows[4][column].object;
        if (!source || !target || source[0x18] != 2 || target[0x18] != 2) continue;
        std::memcpy(OptionState(target) + 0x34, OptionState(source) + 0x34, 4 * sizeof(float));
        *reinterpret_cast<unsigned*>(target + 0x68) = *reinterpret_cast<const unsigned*>(source + 0x68);
    }
    ApplyCircuitLayout();
}

void __cdecl CloseCircuitLayout(BYTE* screen) {
    if (circuitLayout.owner != screen) return;
    if (OptionPackage(*reinterpret_cast<const char**>(screen + 0x0C)) == circuitLayout.package) {
        for (const auto& row : circuitLayout.rows)
            for (const auto& item : row) MoveOption(item.object, item.originalY);
    }
    circuitLayout = {};
}

__declspec(naked) void OptionsClosing() {
    __asm {
        pushfd
        pushad
        push ecx
        call CloseCircuitLayout
        add esp, 4
        popad
        popfd
        mov dword ptr [ecx], 006C5DCCh
        push 004B8046h
        ret
    }
}

void DrawOpponents(BYTE* screen, const RaceOptions& options) {
    char object[24];
    const char* const values[] = {"0", "1", "2", "3"};
    sprintf_s(object, "Option%uData", options.opponentRow);
    SetOptionText(*reinterpret_cast<const char**>(screen + 0x0C), object, values[ChosenOpponents(options)]);
}

void __fastcall ChangeOpponents(BYTE* screen, void*, unsigned message) {
    auto* options = MenuOptions();
    const int limit = OpponentLimit();
    if (!options || !limit || (message != left && message != right)) return;
    const int choices = limit - options->minimum + 1;
    const int offset = ChosenOpponents(*options) - options->minimum;
    options->opponents = options->minimum + (offset + (message == right ? 1 : choices - 1)) % choices;
    DrawOpponents(screen, *options);
}

void __stdcall UpdateOptionArrows(BYTE* screen) {
    // Focus animations can restore the positions authored in the package.
    if (circuitLayout.owner == screen) ApplyCircuitLayout();
    reinterpret_cast<void (__stdcall*)(BYTE*)>(0x4B8C30)(screen);
    if (QuickOptions() != &quickCircuit) return;
    // The PC menu polls mouse hits for its first four rows only.
    if (!*reinterpret_cast<const BYTE*>(0x7064B2)) return;
    auto* package = OptionPackage(*reinterpret_cast<const char**>(screen + 0x0C));
    const float x = static_cast<float>(*reinterpret_cast<const int*>(0x70649C) - 320);
    const float y = static_cast<float>(*reinterpret_cast<const int*>(0x7064A0) - 240);
    const unsigned hashes[] = {0xEB82A99D, 0x750DA6E3}; // Option5's left and right buttons
    const unsigned actions[] = {left, right};
    for (int i = 0; i < 2; ++i) {
        auto* button = FindOptionObject(package, hashes[i]);
        if (!button || (button[0x1C] & 1)) continue;
        bool hit;
        __asm {
            push y
            push x
            mov ecx, button
            mov eax, 004F7660h
            call eax
            add esp, 8
            mov hit, al
        }
        if (hit) {
            ChangeOpponents(screen, nullptr, actions[i]);
            break;
        }
    }
}

void __cdecl AddOpponentOptions(BYTE* screen) {
    auto* options = MenuOptions();
    if (!options) return;
    const unsigned row = options->opponentRow;
    ShowOptionRow(screen, row, reinterpret_cast<ChangeOption>(&ChangeOpponents));
    char object[24];
    sprintf_s(object, "Option%uTextString", row);
    const auto* package = *reinterpret_cast<const char**>(screen + 0x0C);
    if (options == &quickCircuit) OpenCircuitLayout(screen, package);
    SetOptionText(package, object, "Opponents:");
    DrawOpponents(screen, *options);
    if (InQuickRace() || !OpponentLimit()) return;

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
    const int locals = *reinterpret_cast<const int*>(0x78A320);
    if (locals == 1) {
        if (const auto* options = QuickOptions()) return options->opponents;
    } else if (locals == 2) {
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

__declspec(naked) void SetComputedOpponentCount() {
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

bool IsQuickDriftRace() {
    return QuickOptions() == &quickDrift && *reinterpret_cast<const int*>(0x78A320) == 1;
}

void __cdecl ShuffleDriftGrid() {
    // Quick Race Drift rivals only have scores. The car roster has one entry.
    if (!IsQuickDriftRace()) reinterpret_cast<void (__cdecl*)()>(0x4B4610)();
}

int __cdecl DriftScoreCount() {
    return IsQuickDriftRace() ? 1 + *reinterpret_cast<const int*>(0x78A324) : gridCapacity;
}

// The builder subtracts the number of human records from EDX to get the
// number of simulated rivals. The reset path then registers those records.
__declspec(naked) void LoadDriftScoreCountEdx() {
    __asm {
        pushfd
        pushad
        call DriftScoreCount
        mov [esp+14h], eax
        popad
        popfd
        ret
    }
}

__declspec(naked) void LoadDriftScoreCountEax() {
    __asm {
        pushfd
        pushad
        call DriftScoreCount
        mov [esp+1Ch], eax
        popad
        popfd
        ret
    }
}

// The live scoring loop subtracts the number of cars from ECX, then looks up
// that many virtual rivals by ID. A rival outside the score table has no record.
__declspec(naked) void LoadDriftScoreCountEcx() {
    __asm {
        pushfd
        pushad
        call DriftScoreCount
        mov [esp+18h], eax
        popad
        popfd
        ret
    }
}

__declspec(naked) void LoadDriftScoreCountEdi() {
    __asm {
        pushfd
        pushad
        call DriftScoreCount
        mov [esp], eax
        popad
        popfd
        ret
    }
}

__declspec(naked) void ResetDriftScoreCount() {
    __asm {
        pushfd
        pushad
        call DriftScoreCount
        mov [ebp-18h], eax
        popad
        popfd
        ret
    }
}

// Lap Knockout eliminates one driver each lap until only the winner remains.
__declspec(naked) void SetKnockoutLaps() {
    __asm {
        pushfd
        push edx
        cmp dword ptr ds:[00777B4Ch], 2
        jne writeLaps
        cmp dword ptr ds:[0078A320h], 1
        jne writeLaps
        mov edx, ds:[0078A324h]
    writeLaps:
        mov ds:[0078A31Ch], edx
        pop edx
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

void FillGridPositions(BYTE* entries, int total) {
    // Preserve valid positions after the native shuffle and fill in the gaps
    // left by duplicate positions or by shrinking the Quick Race grid.
    unsigned occupied = 0;
    for (int i = 0; i < total; ++i) {
        BYTE* entry = entries + i * raceEntrySize;
        const unsigned spot = entry[3];
        if (spot >= 1 && spot <= static_cast<unsigned>(total) && !(occupied & (1u << spot))) {
            occupied |= 1u << spot;
        } else {
            entry[3] = 0;
        }
    }
    for (int i = 0, spot = 1; i < total; ++i) {
        auto& position = entries[i * raceEntrySize + 3];
        if (position) continue;
        while (occupied & (1u << spot)) ++spot;
        position = static_cast<BYTE>(spot++);
    }
}

void __cdecl FinishOpponentGrid() {
    const int locals = *reinterpret_cast<const int*>(0x78A320);
    const bool split = locals == 2 && SplitOptions();
    const auto* quick = QuickOptions();
    if (!split && (locals != 1 || !quick || quick == &quickDrift)) return;
    const int opponents = *reinterpret_cast<const int*>(0x78A324);
    if (opponents < (split ? 1 : 0) || opponents > OpponentLimit()) return;

    auto* entries = *reinterpret_cast<BYTE**>(0x78A418);
    const int total = (split ? static_cast<int>(SelectedSplitPlayers()) : locals) + opponents;
    if (!entries || *reinterpret_cast<const int*>(0x78A41C) < total) return;
    FillGridPositions(entries, total);
    if (!split) return;

    const auto hash = reinterpret_cast<unsigned (__cdecl*)(const char*, ...)>(0x4F42F0);
    for (int i = 0; i < total; ++i) {
        auto* entry = entries + i * raceEntrySize;
        if (*reinterpret_cast<const int*>(entry + 4) != 2) continue;
        // Preset and generated AI rides use different texture setup paths.
        *reinterpret_cast<unsigned*>(entry + 0x454) = hash("DUMMY_SKIN%d", i + 1);
        *reinterpret_cast<unsigned*>(entry + 0x458) = hash("DUMMY_WHEEL%d", i + 1);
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
        {0x43DDDD, "\xC7\x45\xE8\x04\x00\x00\x00", 7, 0xE8, ResetDriftScoreCount},
        {0x43E0E8, "\xBA\x04\x00\x00\x00", 5, 0xE8, LoadDriftScoreCountEdx},
        {0x43EC59, "\xB9\x04\x00\x00\x00", 5, 0xE8, LoadDriftScoreCountEcx},
        {0x44BEAC, "\x8B\xD1\x8B\x4C\x24\x10", 6, 0xE8, KeepOpponentsWithLeader},
        {0x44BED9, "\xD9\x04\x8D\x04\xA4\x78\x00", 7, 0xE8, LoadPaceGain},
        {0x497CB8, "\xBF\x04\x00\x00\x00", 5, 0xE8, LoadDriftScoreCountEdi},
        {0x4A0229, "\xB8\x04\x00\x00\x00", 5, 0xE8, LoadDriftScoreCountEax},
        {0x4A2CB3, "\xBF\x04\x00\x00\x00", 5, 0xE8, LoadDriftScoreCountEdi},
        {0x4B4A13, "\x89\x0D\x24\xA3\x78\x00", 6, 0xE8, SetComputedOpponentCount},
        {0x4B4A1B, "\xC7\x05\x24\xA3\x78\x00\x00\x00\x00\x00", 10, 0xE8, SetOpponentCount},
        {0x4B4C63, "\x89\x0D\x24\xA3\x78\x00", 6, 0xE8, SetComputedOpponentCount},
        {0x4B4C6B, "\xC7\x05\x24\xA3\x78\x00\x00\x00\x00\x00", 10, 0xE8, SetOpponentCount},
        {0x4B4E93, "\x89\x0D\x24\xA3\x78\x00", 6, 0xE8, SetComputedOpponentCount},
        {0x4B4F05, "\x89\x15\x1C\xA3\x78\x00", 6, 0xE8, SetKnockoutLaps},
        {0x4B55F4, "\x89\x0D\x24\xA3\x78\x00", 6, 0xE8, SetComputedOpponentCount},
        {0x4B5600, "\x89\x0D\x24\xA3\x78\x00", 6, 0xE8, SetComputedOpponentCount},
        {0x4B59EA, "\x89\x0D\x24\xA3\x78\x00", 6, 0xE8, SetComputedOpponentCount},
        {0x4B5BEC, "\xE8\x1F\xEA\xFF\xFF", 5, 0xE8, ShuffleDriftGrid},
        {0x4B5C61, "\x8B\x3D\xC8\x7C\x77\x00", 6, 0xE8, GridReady},
        {0x4B8040, "\xC7\x01\xCC\x5D\x6C\x00", 6, 0xE9, OptionsClosing},
        {0x4B813F, "\xE8\xEC\x0A\x00\x00", 5, 0xE8, reinterpret_cast<void(*)()>(&UpdateOptionArrows)},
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
