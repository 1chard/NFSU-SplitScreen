#include "SplitControls.h"
#include "SplitControlState.h"
#include "FourPlayersRace.h"
#include "SplitMenu.h"
#include "ExtraPadBindings.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <cstring>

extern "C" void FourPlayerCameraStick(int seat, short x, short y);
extern "C" void camera_begin_input(int focused, int keyboardSeat);
extern "C" void camera_stick(int seat, short x, short y);
extern "C" void camera_end_input();

namespace {
PadLog logger;
ControlState current[4], previous[4], idle;
bool active;
int extraPauseOwner = -1;
SplitPauseInput pauseInput;
struct {
    WORD held[4]{};
    bool sampled = false, skipQueued = false;
} lineupInput;

int* SplitCoordinator() {
    if (*reinterpret_cast<const int*>(0x77A920) != 6 ||
        *reinterpret_cast<const int*>(0x78A320) != 2) return nullptr;
    return *reinterpret_cast<int* const*>(0x7361F0);
}

bool GameFocused() {
    DWORD foreground = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
    return foreground == GetCurrentProcessId();
}

void QueueRaceEvent(int* race, int event, int argument) {
    reinterpret_cast<void (__stdcall*)(int*, int, int)>(0x421C00)(race, event, argument);
}

void SampleLineup(int* race) {
    if (!GameFocused() || !*reinterpret_cast<const int*>(0x736378)) {
        lineupInput.sampled = false;
        return;
    }
    bool pressed = false;
    for (unsigned seat = 2; seat < SelectedSplitPlayers(); ++seat) {
        XINPUT_STATE pad{};
        ReadSplitPad(seat, &pad);
        const WORD buttons = pad.Gamepad.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START);
        pressed |= lineupInput.sampled && (buttons & ~lineupInput.held[seat]);
        lineupInput.held[seat] = buttons;
    }
    lineupInput.sampled = true;
    if (pressed && !lineupInput.skipQueued) {
        // The intro frontend queues event 4 (0x4959BC) to start the countdown.
        QueueRaceEvent(race, 4, 0);
        lineupInput.skipQueued = true;
    }
}

int PauseOwner(const int* race) {
    // The pause action (0x43199A) passes the logical port to race event 5.
    // 0x4236D9 stores it at +0x1C, and MU_Pause_PC uses that same field
    // at 0x4CD698 to calculate its accepted frontend device mask.
    if (*race != 7 && *race != 11) return -1;
    if (FourPlayersActive() && extraPauseOwner >= 2 && race[7] == (extraPauseOwner & 1))
        return extraPauseOwner;
    return race[7] == 1 ? 1 : 0;
}

// U1's mapper reads the current DI buffer through 0x736500, but its button
// loop also addresses 0x71D8A8 directly. Use a private binding record and
// temporarily supply this driver's state to both buffers on the game thread.
void MapExtraPad(int seat, const XINPUT_STATE& pad) {
    const int slot = seat & 1;
    auto device = reinterpret_cast<IDirectInputDevice8A* const*>(0x71D89C)[slot];
    auto sampled = *reinterpret_cast<DIJOYSTATE2**>(0x736500);
    DIJOYSTATE2 state;
    if (!sampled || !ConvertSplitPad(device, pad, state)) return;
    for (int row = 0; row < 6; ++row) {
        const auto source = reinterpret_cast<const BYTE*>(0x78DAA8) + row * 0x270;
        int index, type;
        std::memcpy(&index, source + 0x130, 4);
        std::memcpy(&type, source + 0x134, 4);
        if (index != slot || type < 0x14 || type > 0x16) continue;
        alignas(4) BYTE record[0x270];
        std::memcpy(record, source, sizeof(record));
        CopyPhysicalPadBindings(SplitSeatPadSlot(seat), record);
        std::memcpy(record + 8, &idle, 12);
        DIJOYSTATE2& buttons = reinterpret_cast<DIJOYSTATE2*>(0x71D8A8)[slot];
        DIJOYSTATE2& axes = sampled[slot];
        const DIJOYSTATE2 savedButtons = buttons, savedAxes = axes;
        buttons = axes = state;
        __asm {
            lea esi, record
            mov eax, 004070A0h
            call eax
        }
        buttons = savedButtons;
        axes = savedAxes;
        std::memcpy(&current[seat], record + 8, 12);
        return;
    }
}

void Sample(int owner) {
    const int count = FourPlayersActive() ? static_cast<int>(SelectedSplitPlayers()) : 2;
    XINPUT_STATE raw[4]{};
    bool present[4]{};
    int keyboardSeat = -1;
    for (int i = 0; i < count; ++i) {
        present[i] = ReadSplitPad(i, &raw[i]);
        if (!present[i] && keyboardSeat < 0) keyboardSeat = i;
    }
    const bool focused = GameFocused();
    const int joinedKeyboard = SplitKeyboardSeat();
    if (joinedKeyboard != -2) keyboardSeat = joinedKeyboard;
    camera_begin_input(focused && owner < 0, keyboardSeat);
    const bool poll = focused && *reinterpret_cast<const int*>(0x736378);
    for (int i = 0; i < count; ++i) {
        previous[i] = current[i];
        current[i] = {};
        bool cameraActive = focused && owner < 0;
        auto stick = i < 2 ? camera_stick : FourPlayerCameraStick;
        stick(i, cameraActive ? raw[i].Gamepad.sThumbRX : 0, cameraActive ? raw[i].Gamepad.sThumbRY : 0);
        if (poll && i >= 2 && present[i]) {
            // A button held through the cutscene must be released before it
            // can trigger a driving action or pause on the countdown.
            auto& buttons = raw[i].Gamepad.wButtons;
            lineupInput.held[i] &= buttons;
            buttons &= ~lineupInput.held[i];
            MapExtraPad(i, raw[i]);
        }
    }
    // Only consume records on frames where the original poll updated them.
    if (poll)
        ReadControlRecords(reinterpret_cast<const BYTE*>(0x78DAA8),
                           joinedKeyboard == -2 && keyboardSeat < 0 ? 0 : keyboardSeat, current);
    pauseInput.Sample(owner, current);
#ifdef NFSU_SPLIT_QA
    if (count > 2) {
        for (int seat = 0; seat < count; ++seat) {
            if (std::memcmp(&previous[seat], &current[seat], sizeof(ControlState))) {
                const auto& state = current[seat];
                logger("Four-input QA P%d gas=%u brake=%u steer=%u buttons=%08X",
                       seat + 1, state.gas, state.brake, state.steer, state.buttons);
            }
        }
    }
#endif
}

ControlState* __cdecl Route(ControlState* stock, int port, ControlState** old) {
    auto race = SplitCoordinator();
    if (port == 0) {
        if (!race) lineupInput = {};
        else if (*race == 3 && FourPlayersActive()) SampleLineup(race);
        else lineupInput.sampled = lineupInput.skipQueued = false;
    }
    if (!race || (*race != 4 && *race != 7 && *race != 11)) {
        if (active) {
            camera_end_input();
            for (auto& state : current) state = {};
            extraPauseOwner = -1;
            pauseInput = {};
            active = false;
        }
        if (port < 2) return stock;
        *old = &idle;
        return &idle;
    }
    if (port == 0) {
        if (!active) logger("Split race: using per-device control settings");
        const int owner = PauseOwner(race);
        if (owner < 0 && pauseInput.owner >= 0) extraPauseOwner = -1;
        Sample(owner);
        active = true;
    }
    if (port < 0 || port >= 4) return stock;
    if (port >= 2 && (!FourPlayersActive() || static_cast<unsigned>(port) >= SelectedSplitPlayers() || pauseInput.owner >= 0)) {
        *old = &idle;
        return &idle;
    }
    if (pauseInput.owner >= 2 && port == (pauseInput.owner & 1)) port = pauseInput.owner;
    *old = &previous[port];
    return &current[port];
}

// Multiple human drivers may submit a pause in one dispatch. Race event 5
// is queued, so the owner cannot be read back from the coordinator until
// after dispatch. Keep the first request, exactly as the menu expects.
void __stdcall QueuePause(int* race, int event, int port) {
    if (race && race == SplitCoordinator() && (*race == 4 || *race == 7 || *race == 11)) {
        int owner = PauseOwner(race);
        if (owner >= 2 && port == (owner & 1)) port = owner;
        if ((owner >= 0 && owner != port) || !pauseInput.AcceptRequest(port)) return;
        // The PC pause frontend only has two physical joystick records.
        // While it is open, feed the same alias from the real owner's state.
        extraPauseOwner = port >= 2 ? port : -1;
        port &= 1;
    }
    QueueRaceEvent(race, event, port);
}

__declspec(naked) void ReadMappedPort() {
    __asm {
        // ECX carries the engine status output; arguments are port and history.
        push [esp+8]
        push [esp+8]
        mov eax, 00405980h
        call eax
        add esp, 8
        push [esp+8]
        push [esp+8]
        push eax
        call Route
        add esp, 12
        ret
    }
}
}

bool InstallSplitControls(PadLog log) {
    auto call = reinterpret_cast<BYTE*>(0x573E05);
    auto pause = reinterpret_cast<BYTE*>(0x4319A8);
    if (memcmp(call, "\xe8\x76\x1b\xe9\xff", 5) ||
        memcmp(pause, "\xe8\x53\x02\xff\xff", 5)) return false;
    DWORD old, oldPause;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    if (!VirtualProtect(pause, 5, PAGE_EXECUTE_READWRITE, &oldPause)) {
        VirtualProtect(call, 5, old, &old);
        return false;
    }
    logger = log;
    uintptr_t offset = reinterpret_cast<uintptr_t>(&ReadMappedPort) - reinterpret_cast<uintptr_t>(call+5);
    memcpy(call+1, &offset, 4);
    offset = reinterpret_cast<uintptr_t>(&QueuePause) - reinterpret_cast<uintptr_t>(pause+5);
    memcpy(pause+1, &offset, 4);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    FlushInstructionCache(GetCurrentProcess(), pause, 5);
    VirtualProtect(call, 5, old, &old);
    VirtualProtect(pause, 5, oldPause, &oldPause);
    return true;
}

namespace {
constexpr uintptr_t originalPorts = 0x73B260;
constexpr size_t portSize = 0x18C;
alignas(16) BYTE ports[4][portSize];

void __cdecl InitFourPorts() {
    reinterpret_cast<void (__cdecl*)()>(0x5741C0)();
    for (int i = 2; i < 4; ++i)
        std::memcpy(ports[i] + 0x178, &i, sizeof(i));
}
}

bool InstallFourPlayerInput(PadLog log) {
    // A port has self-referential binding lists. Once the pool is in use
    // outstanding nodes already point back to the old storage.
    if (*reinterpret_cast<void**>(0x7345CC)) {
        log("Four-player input requires installation before input initialization");
        return false;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(ports);
    struct Change {
        uintptr_t address, before, after;
        size_t size = 4;
        DWORD protection = 0;
    };
    // Only decoded x86 address operands are redirected. 0x6714F1 happens
    // to contain the same four bytes as an address but is a relative CALL.
    // 0x73B578 itself remains the event queue; only the two loop ends move.
    const auto ref = [base](uintptr_t address, uintptr_t original) {
        return Change{address, original, base + (original - originalPorts)};
    };
    Change changes[] = {
        ref(0x42D706,0x73B3EC), ref(0x42D70B,0x73B3EC), ref(0x42F2B2,0x73B3BA),
        ref(0x482874,0x73B4A4), ref(0x4828A4,0x73B4A4), ref(0x4828AB,0x73B4A4),
        ref(0x482B37,0x73B4C8), ref(0x482B40,0x73B4C9), ref(0x4B5CA0,0x73B3E8),
        ref(0x4B5CD3,0x73B3E8), ref(0x4B5DC4,0x73B3E8), ref(0x4B5E5D,0x73B3E8),
        ref(0x573C46,originalPorts), ref(0x573DF3,originalPorts), ref(0x573FE8,0x73B318),
        ref(0x574031,originalPorts), ref(0x5740CA,originalPorts), ref(0x574127,originalPorts),
        ref(0x5741CE,0x73B3D8), ref(0x5741D4,0x73B564), ref(0x5742D2,originalPorts),
        ref(0x692A42,originalPorts), ref(0x69694D,originalPorts),
        {0x573E41,0x73B578,base + sizeof(ports)},       // input scanner
        {0x574309,0x73B578,base + 2 * portSize},        // stock replay format
        {0x692A3B,2,4,1}, {0x696946,2,4,1},             // vector ctor / dtor
        {0x5741C8,0x16B0,0x2D30}, {0x5741EF,160,320},   // 0x30 + 320 binding nodes of 0x24
        {0x57426C,2,4,1}, {0x5741B2,2,4,1},             // initialise / reset device change handlers
        {0x447272,0x5741C0 - 0x447276,reinterpret_cast<uintptr_t>(&InitFourPorts) - 0x447276},
    };
    const auto first = *reinterpret_cast<uintptr_t*>(originalPorts);
    if (first && first != originalPorts) {
        log("Four-player input found an active binding list");
        return false;
    }
    for (const auto& change : changes) {
        if (std::memcmp(reinterpret_cast<void*>(change.address), &change.before, change.size)) {
            log("Four-player input: unexpected operand at %p", reinterpret_cast<void*>(change.address));
            return false;
        }
    }
    size_t writable = 0;
    for (auto& change : changes) {
        if (!VirtualProtect(reinterpret_cast<void*>(change.address), change.size,
                            PAGE_EXECUTE_READWRITE, &change.protection)) break;
        ++writable;
    }
    const bool ready = writable == sizeof(changes) / sizeof(changes[0]);
    if (ready) {
        if (first == originalPorts) {
            // ASI loaders can attach after CRT globals but before input startup.
            auto construct = reinterpret_cast<void (__thiscall*)(void*)>(0x5739C0);
            for (auto& port : ports) construct(port);
        }
        for (const auto& change : changes) {
            auto site = reinterpret_cast<void*>(change.address);
            std::memcpy(site, &change.after, change.size);
            FlushInstructionCache(GetCurrentProcess(), site, change.size);
        }
    }
    while (writable) {
        auto& change = changes[--writable];
        DWORD ignored;
        VirtualProtect(reinterpret_cast<void*>(change.address), change.size, change.protection, &ignored);
    }
    if (ready) log("Four logical input ports installed");
    return ready;
}
