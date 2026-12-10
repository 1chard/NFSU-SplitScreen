#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "FourPlayersRace.h"
#include "FourPlayerGarage.h"
#include "SplitMenu.h"
#ifdef NFSU_SPLIT_QA
#include "../tests/FourPlayerFinishFixture.h"
#endif

extern "C" int PrepareFourPlayerViews(int seats);
extern "C" void ReleaseFourPlayerViews();
extern "C" int FourPlayerView(int seat);

namespace {
using uint = std::uint32_t;
template<class T> T& At(uint address) { return *reinterpret_cast<T*>(address); }
constexpr uint kRace = 0x78A2F0, kBySeat = 0x7361B4, kInOrder = 0x7361BC;
constexpr uint kCount = 0x7361C4, kIds = 0x78A410;
constexpr int kEntrySize = 0x750;
struct PlayerList {
    void* bySeat[4];
    void* inOrder[4];
    int count;
} players;
int ids[4];
int creating = -1;
bool active = false;
int raceSeats;
PadLog logger;

// The stock executable uses both lookup tables directly. Relocate the
// operands for a four-player race only. Keep P1/P2 visible to other ASIs.
struct Replacement { uint operand, stock, expanded; };
std::array<Replacement, 272> bindings;
size_t bindingCount;
struct Call { uint site, target; void* hook; };

bool Write(uint address, const void* bytes, size_t size) {
    DWORD old, unused;
    if (!VirtualProtect(reinterpret_cast<void*>(address), size, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(reinterpret_cast<void*>(address), bytes, size);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), size);
    VirtualProtect(reinterpret_cast<void*>(address), size, old, &unused);
    return true;
}

template<size_t N> void Bind(const uint (&sites)[N], uint native, const void* replacement) {
    for (uint site : sites) {
        bindings[bindingCount++] = {site, native, reinterpret_cast<uint>(replacement)};
    }
}

void MakeBindings() {
    // The Widescreen Fix overlay and the native AI pace update still use
    // the two-seat mirror. SplitOpponents handles the additional AI targets.
    static constexpr uint seat[] = {
        0x424F13, 0x429B4F, 0x42B23C, 0x42BC7D, 0x430C76, 0x44A8F2, 0x44BE52, 0x456BCD,
        0x47BB64, 0x47BC65, 0x47BD2D, 0x47BEE4, 0x47C208, 0x47EB52, 0x47EC38, 0x47EC50,
        0x4889E8, 0x494BBE, 0x494C46, 0x49BF0E, 0x49F8EC, 0x49FB63, 0x4A83DF,
        0x4A8408, 0x4A8637, 0x4A8D91, 0x4A8E01, 0x4A9230, 0x4A9240, 0x4BE51F, 0x4BE555,
        0x4BE6EF, 0x4BEA29, 0x4BEA61, 0x4BECD0, 0x4BEF26, 0x4BEFDF, 0x4BF015, 0x4BF0E5,
        0x4BF18F, 0x4BF1C5, 0x4BF4C5, 0x4BF7DF, 0x4BF815, 0x4BF8CF, 0x4BF905, 0x4BF9BF,
        0x4BF9F5, 0x4BFAAF, 0x4BFAE5, 0x4BFC2D, 0x4BFC65, 0x4BFCD5, 0x4BFDB5, 0x4BFE94,
        0x4BFF6B, 0x4C00B5, 0x4C0191, 0x4C01C6, 0x4C0537, 0x4C0578, 0x4C062A, 0x4C08CC,
        0x4C0901, 0x4C1F38, 0x4CD619, 0x4CDAC6, 0x4CDB07, 0x4CDC4D, 0x4CDCAB, 0x4CDCFF,
        0x4DC9F2, 0x57520D, 0x58ECA6,
    };
    Bind(seat, 0x7361B4, players.bySeat);
    static constexpr uint seat2[] = {
        0x429B47, 0x42E76D, 0x430C7F, 0x44BE5B, 0x456BD3, 0x47BD36, 0x47EB5E, 0x47EC44,
        0x4BE538, 0x4BEA45, 0x4BEFF8, 0x4BF1A8, 0x4BF7F8, 0x4BF8E8, 0x4BF9D8,
        0x4BFAC8, 0x4BFC49, 0x4C01AA, 0x4C055C, 0x4C08E5, 0x4CD631, 0x4CDAEB, 0x4CDC6A,
        0x4CDCC8, 0x4CDD1D, 0x4DCA0F, 0x58ECAF,
    };
    Bind(seat2, 0x7361B8, players.bySeat + 1);
    static constexpr uint order[] = {
        0x408213, 0x40836B, 0x420C1E, 0x421133, 0x421EB7, 0x422196, 0x422385,
        0x422C57, 0x423A53, 0x423A83, 0x423C36, 0x423C93, 0x4241F3, 0x426F43, 0x427053,
        0x42B221, 0x42B289, 0x42B29D, 0x42BC73, 0x42DB73, 0x4309E3, 0x4311A3, 0x4311E3,
        0x431217, 0x431296, 0x434FA3, 0x435877, 0x435B63, 0x435BA6, 0x447793, 0x44BEC6,
        0x456C52, 0x47EC58, 0x47EC64, 0x47EC70, 0x47EC7C, 0x47EFF5, 0x47F039, 0x47F1AE,
        0x47F3C3, 0x47F533, 0x47F5C9, 0x47F61E, 0x47F786, 0x47F923, 0x47F983, 0x48BD7B,
        0x570DFD, 0x5711A0, 0x579CA3, 0x58EBBB,
    };
    Bind(order, 0x7361BC, players.inOrder);
    static constexpr uint order2[] = {
        0x42B28F, 0x42B297, 0x5711B1,
    };
    Bind(order2, 0x7361C0, players.inOrder + 1);
    static constexpr uint count[] = {
        0x408201, 0x420C15, 0x42111E, 0x42113D, 0x421EAA, 0x421EC3,
        0x42217A, 0x4221A4, 0x42225A, 0x42227D, 0x42236E, 0x4223AE, 0x423A3C, 0x423A5D,
        0x423A72, 0x423A8D, 0x423C26, 0x423C40, 0x423C85, 0x423C9D, 0x4241E6, 0x424202,
        0x426EFC, 0x426F2E, 0x427014, 0x427046, 0x429B33, 0x42B1B2, 0x42B227, 0x42B278,
        0x42BC58, 0x42BC6C, 0x42D935, 0x42DB05, 0x42DB5F, 0x42E45F, 0x42E555, 0x42E6CF,
        0x42E74A, 0x42E871, 0x42E8ED, 0x42E91F, 0x42EA2B, 0x42EA49, 0x42EB36, 0x42ECCA,
        0x43099C, 0x4309CA, 0x431192, 0x4311C1, 0x4311ED, 0x434F81, 0x4350AB, 0x435B4D,
        0x435B93, 0x447784, 0x44779D, 0x47BBFA, 0x47BEF0, 0x47C1FB, 0x47EB43,
        0x47EC15, 0x47EFDA, 0x47F00C, 0x47F01F, 0x47F08A, 0x47F193, 0x47F1F6, 0x47F3A9,
        0x47F3E2, 0x47F51A, 0x47F560, 0x47F600, 0x47F666, 0x47F77B, 0x47F79B, 0x47F902,
        0x47F950, 0x47F971, 0x47F9B1, 0x4C1F29, 0x579C96, 0x579CBB, 0x58EBA8,
    };
    Bind(count, 0x7361C4, &players.count);
    // PostRaceResults.fng contains four rows. Its constructor and refresh
    // handlers sum the human, rival and network counts to select visible
    // rows. Keep the two-seat bootstrap count elsewhere in the game.
    static constexpr uint resultHumans[] = {
        0x497CA2, 0x497D88, 0x497DE2, 0x49BB69, 0x49BBDD, 0x49BC1E,
        0x49BC49, 0x49BCD9, 0x49BD14, 0x49BD5D, 0x49BD85, 0x49BDC1,
        0x49BE02, 0x49BE28,
    };
    Bind(resultHumans, 0x78A320, &players.count);
    static constexpr uint destroyLast[] = {0x422268};
    // At this site 0x7361B8 is inOrder[-1], not bySeat[1].
    Bind(destroyLast, kInOrder - 4, reinterpret_cast<BYTE*>(players.inOrder) - sizeof(void*));
    static constexpr uint indexedIds[] = {
        0x40A2EF, 0x4223D6, 0x496F39, 0x4972B9, 0x497449, 0x4A0D99, 0x4A46E0
    };
    Bind(indexedIds, kIds, ids);
    static_assert(std::size(seat) + std::size(seat2) + std::size(order) + std::size(order2) +
        std::size(count) + std::size(resultHumans) + std::size(destroyLast) + std::size(indexedIds)
        <= std::tuple_size_v<decltype(bindings)>);
}

bool Rebind(bool expand) {
    bool compatible = true;
    for (size_t slot = 0; slot < bindingCount; ++slot) {
        const auto& item = bindings[slot];
        uint actual = At<uint>(item.operand);
        if (actual != (expand ? item.stock : item.expanded)) {
            logger("Four players: incompatible table operand at %08X (%08X)", item.operand, actual);
            compatible = false;
        }
    }
    if (!compatible) return false;
    size_t i = 0;
    for (; i < bindingCount; ++i) {
        const auto& item = bindings[i];
        uint src = expand ? item.stock : item.expanded;
        uint dst = expand ? item.expanded : item.stock;
        if (At<uint>(item.operand) != src || !Write(item.operand, &dst, sizeof dst)) {
            logger("Four players: table operand mismatch or write failure at %08X", item.operand);
            break;
        }
    }
    if (i == bindingCount) return true;
    while (i) {
        const auto& item = bindings[--i];
        uint previous = expand ? item.stock : item.expanded;
        Write(item.operand, &previous, sizeof previous);
    }
    return false;
}

void Mirror() {
    std::memcpy(reinterpret_cast<void*>(kBySeat), players.bySeat, 2 * sizeof(void*));
    std::memcpy(reinterpret_cast<void*>(kInOrder), players.inOrder, 2 * sizeof(void*));
    At<int>(kCount) = (std::min)(2, players.count);
}


void AddSpec(BYTE* spec) {
    __asm {
        mov edi, spec
        push 078A2F0h
        mov eax, 04322A0h
        call eax
    }
}
BYTE* Entries() { return At<BYTE*>(0x78A418); }
int& EntriesCount() { return At<int>(0x78A41C); }
bool HasHumanEntries(int seats) {
    if (seats < 3 || seats > 4 || EntriesCount() < seats || !Entries()) return false;
    for (int i = 0; i < seats; ++i) {
        const BYTE* spec = Entries() + i * kEntrySize;
        if (spec[1] != i || *reinterpret_cast<const int*>(spec + 4) != 1 || spec[0x734]) return false;
    }
    return true;
}

void __cdecl BuildDriftScores(int options) {
    // The drift starter builds the score table immediately after AddRacer,
    // before MakeCars relocates any in-race data. The list at 0x77B1A0
    // has four 0x28-byte records; the builder derives its size from humans.
    auto& locals = At<int>(0x78A320);
    const int original = locals;
    const int seats = SelectedSplitPlayers();
    if (FourPlayersRequested() && HasHumanEntries(seats)) locals = seats;
    reinterpret_cast<void(__cdecl*)(int)>(0x43DE90)(options);
    locals = original;
}

void AddExtraEntries() {
    if (EntriesCount() != 2 || At<int>(0x78A320) != 2 || !FourPlayersRequested()) return;
    BYTE* entries = Entries();
    if (!entries || At<int>(kIds) != 0 || At<int>(kIds + 4) != 1) return;
    // The secondary human-ID array has only two elements. AddRacer leaves it
    // alone once both are full and still appends each spec to its 30-entry roster.
    const int seats = SelectedSplitPlayers();
    for (int seat = 2; seat < seats; ++seat) {
        alignas(16) BYTE spec[kEntrySize];
        std::memcpy(spec, entries + (seat - 2) * kEntrySize, sizeof spec);
        spec[1] = static_cast<BYTE>(seat);
        spec[3] = static_cast<BYTE>(seat + 1);
        if (const void* ride = FourPlayerRide(seat))
            reinterpret_cast<void(__stdcall*)(void*,const void*)>(0x4323F0)(spec + 0x10, ride);
        auto hash = reinterpret_cast<uint(__cdecl*)(const char*, ...)>(0x4F42F0);
        *reinterpret_cast<uint*>(spec + 0x454) = hash("DUMMY_SKIN%d", seat + 1);
        *reinterpret_cast<uint*>(spec + 0x458) = hash("DUMMY_WHEEL%d", seat + 1);
        sprintf_s(reinterpret_cast<char*>(spec + 0x73C), 16, "Player %d", seat + 1);
        AddSpec(spec);
    }
    logger("Four players: built %d race entries", EntriesCount());
}

__declspec(naked) void AddHumanHook() {
    __asm {
        push dword ptr [esp+4]
        mov eax, 04322A0h
        call eax
        pushad
        call AddExtraEntries
        popad
        ret 4
    }
}

using PlayerCtor = void* (__stdcall*)(void*, int, int);
void* __stdcall NativePlayer(void* storage, int port, int seat) {
    creating = seat;
    auto result = reinterpret_cast<PlayerCtor>(0x42B0D0)(storage, port, seat);
    creating = -1;
    if (active) Mirror();
    return result;
}

void __stdcall MakeCars(void* race) {
    const int seats = SelectedSplitPlayers();
    if (!active && FourPlayersRequested() && HasHumanEntries(seats) && At<int>(kCount) == 0) {
        players = {};
        for (int i = 0; i < 4; ++i) ids[i] = i;
        if (PrepareFourPlayerViews(seats) && Rebind(true)) {
            active = true;
            raceSeats = seats;
            // Mixed grids are already assigned by SplitOpponents.
            if (!At<int>(0x78A324)) {
                for (int i = 0; i < seats; ++i)
                    Entries()[i * kEntrySize + 3] = static_cast<BYTE>(i + 1);
            }
        } else {
            ReleaseFourPlayerViews();
            // Strip only our human specs. Later records may describe traffic.
            std::memmove(Entries() + 2 * kEntrySize, Entries() + seats * kEntrySize,
                         (EntriesCount() - seats) * kEntrySize);
            EntriesCount() -= seats - 2;
            if (const int opponents = At<int>(0x78A324)) {
                for (int i = 0; i < 2 + opponents; ++i)
                    Entries()[i * kEntrySize + 3] = static_cast<BYTE>(i + 1);
            }
            logger("Four players: could not initialize four views or player tables");
        }
    }
    reinterpret_cast<void(__stdcall*)(void*)>(0x422A70)(race);
}

BYTE* CarOf(int seat) {
    BYTE* list = At<BYTE*>(0x7361F8);
    int count = *reinterpret_cast<int*>(list + 0x18);
    auto cars = reinterpret_cast<BYTE**>(list + 0x28);
    for (int i = 0; i < count; ++i)
        if (*reinterpret_cast<short*>(cars[i] + 0xA) == ids[seat]) return cars[i];
    return nullptr;
}
void Attach(BYTE* car, BYTE* player) {
    __asm {
        mov eax, car
        push player
        mov ecx, 0431020h
        call ecx
    }
}

void __stdcall MakePlayers(void* race) {
    reinterpret_cast<void(__stdcall*)(void*)>(0x4222A0)(race);
    if (!active || players.count != 2) return;
    BYTE* cars[2]{};
    void* extra[2]{};
    using Alloc = void*(__cdecl*)(size_t);
    using Free = void(__cdecl*)(void*);
    for (int i = 0; i < raceSeats - 2; ++i) {
        cars[i] = CarOf(i + 2);
        if (!cars[i] || !(extra[i] = reinterpret_cast<Alloc>(0x67121A)(0xA70))) {
            for (void* ptr : extra) if (ptr) reinterpret_cast<Free>(0x671102)(ptr);
            logger("Split race: could not create player %d", i + 3);
            return;
        }
    }
    for (int seat = 2; seat < raceSeats; ++seat) {
        int profile = seat - 2;
        void* original = players.bySeat[profile];
        players.bySeat[seat] = extra[profile];
        creating = seat;
        // The ctor uses a profile index to read the two native settings records.
        // Engine callbacks are registered after construction, with player->port.
        auto player = static_cast<BYTE*>(reinterpret_cast<PlayerCtor>(0x42B0D0)(extra[profile], profile, profile));
        creating = -1;
        players.bySeat[profile] = original;
        *reinterpret_cast<int*>(player + 8) = seat;
        *reinterpret_cast<int*>(player + 0x10) = seat;
        *reinterpret_cast<int*>(player + 0x18) = FourPlayerView(seat);
        *reinterpret_cast<int*>(player + 0x1C) = 0;
        // In Drag the native profile already forces manual transmission.
        if (!At<BYTE>(0x78A344)) {
            const int transmission = FourPlayerTransmission(seat);
            if (transmission == 0 || transmission == 1) player[0x23] = static_cast<BYTE>(transmission);
        }
        sprintf_s(reinterpret_cast<char*>(player + 0x34), 16, "Player %d", seat + 1);
        Attach(cars[profile], player);
        Mirror();
    }
    *reinterpret_cast<void**>(static_cast<BYTE*>(players.bySeat[2]) + 0x14) = players.bySeat[raceSeats == 4 ? 3 : 0];
    if (raceSeats == 4)
        *reinterpret_cast<void**>(static_cast<BYTE*>(players.bySeat[3]) + 0x14) = players.bySeat[2];
    logger("Four players: %d human drivers attached", players.count);
}

// The physics constructor reloads the transmission from a two-seat table.
// When it recreates an extra Drag car, keep the live driver's manual setting.
__declspec(naked) void RestoreDragTransmission() {
    __asm {
        cmp active, 0
        je native
        cmp byte ptr ds:[0078A344h], 0
        je native
        cmp dword ptr [edi+10h], 2
        jb native
        movsx ecx, byte ptr [edi+23h]
    native:
        push 00461520h
        ret
    }
}

void __stdcall DestroyPlayer(void* player) {
    int seat = active ? *reinterpret_cast<int*>(static_cast<BYTE*>(player) + 0x10) : -1;
    reinterpret_cast<void(__stdcall*)(void*)>(0x42BB60)(player);
    if (!active) return;
    logger("Four players: destroyed P%d, %d remain", seat + 1, players.count);
    Mirror();
    if (!players.count) {
        ReleaseFourPlayerViews();
        if (Rebind(false)) {
            active = false;
            logger("Four players: restored two-player tables");
#ifdef NFSU_SPLIT_QA
            ResetFourPlayerFinishFixture();
#endif
        }
    }
}
} // namespace

extern "C" bool FourPlayersActive() { return active; }
int ExpandedRaceRosterSize() {
    const int seats = SelectedSplitPlayers();
    return FourPlayersRequested() && HasHumanEntries(seats) ? seats : 0;
}
extern "C" int FourPlayerCreatingSeat() { return creating; }
extern "C" void* FourPlayerAt(int seat) {
    if (seat < 0 || seat >= (active ? raceSeats : 2)) return nullptr;
    return active ? players.bySeat[seat] : reinterpret_cast<void**>(kBySeat)[seat];
}

bool InstallFourPlayersRace(PadLog log) {
    logger = log;
    MakeBindings();
    Call calls[] = {
        {0x4B4BDE, 0x4322A0, AddHumanHook}, {0x4B4E1C, 0x4322A0, AddHumanHook},
        {0x4B594C, 0x4322A0, AddHumanHook}, {0x4B5BB3, 0x4322A0, AddHumanHook},
        {0x4B5BE4, 0x43DE90, BuildDriftScores}, {0x43ADE8, 0x43DE90, BuildDriftScores},
        {0x4B6264, 0x43DE90, BuildDriftScores}, {0x4B6715, 0x43DE90, BuildDriftScores},
        {0x4B66C6, 0x4322A0, AddHumanHook},
        {0x421FC7, 0x422A70, MakeCars}, {0x421FCD, 0x4222A0, MakePlayers},
        {0x422316, 0x42B0D0, NativePlayer}, {0x422363, 0x42B0D0, NativePlayer},
        {0x422271, 0x42BB60, DestroyPlayer},
        {0x46032D, 0x461520, RestoreDragTransmission},
    };
    for (const auto& hook : calls) {
        if (At<BYTE>(hook.site) != 0xE8 ||
            At<uint>(hook.site + 1) != hook.target - (hook.site + 5)) return false;
    }
    size_t i = 0;
    for (; i < std::size(calls); ++i) {
        const auto& hook = calls[i];
        uint displacement = reinterpret_cast<uint>(hook.hook) - (hook.site + 5);
        if (!Write(hook.site + 1, &displacement, sizeof displacement)) break;
    }
    if (i == std::size(calls)) {
#ifdef NFSU_SPLIT_QA
        if (!InstallFourPlayerFinishFixture(log)) {
            log("Four-player QA: finish fixture could not bind the manager update");
        }
#endif
        return true;
    }
    while (i) {
        const auto& hook = calls[--i];
        uint displacement = hook.target - (hook.site + 5);
        Write(hook.site + 1, &displacement, sizeof displacement);
    }
    return false;
}
