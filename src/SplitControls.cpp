#include "SplitControls.h"
#include "SplitControlState.h"
#include <cstring>

extern "C" void camera_begin_input(int focused, int keyboardSeat);
extern "C" void camera_stick(int seat, short x, short y);
extern "C" void camera_end_input();

namespace {
PadLog logger;
ControlState current[2], previous[2];
bool active;
SplitPauseInput pauseInput;

const int* SplitCoordinator() {
    if (*reinterpret_cast<const int*>(0x77A920) != 6 ||
        *reinterpret_cast<const int*>(0x78A320) != 2) return nullptr;
    return *reinterpret_cast<const int* const*>(0x7361F0);
}

int PauseOwner(const int* race) {
    // The pause action (0x43199A) passes the logical port to race event 5.
    // 0x4236D9 stores it at +0x1C, and MU_Pause_PC uses that same field
    // at 0x4CD698 to calculate its accepted frontend device mask.
    return (*race == 7 || *race == 11) ? (race[7] == 1 ? 1 : 0) : -1;
}

void Sample(int owner) {
    XINPUT_STATE raw[2]{};
    bool present[2] = {ReadSplitPad(0, &raw[0]), ReadSplitPad(1, &raw[1])};
    int keyboardSeat = present[0] && !present[1] ? 1 : 0;
    DWORD foreground = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
    bool focused = foreground == GetCurrentProcessId();
    camera_begin_input(focused && owner < 0, present[0] && present[1] ? -1 : keyboardSeat);
    for (int i = 0; i < 2; ++i) {
        previous[i] = current[i];
        current[i] = {};
        bool cameraActive = focused && owner < 0;
        camera_stick(i, cameraActive ? raw[i].Gamepad.sThumbRX : 0, cameraActive ? raw[i].Gamepad.sThumbRY : 0);
    }
    // Only consume records on frames where the original poll updated them.
    if (focused && *reinterpret_cast<const int*>(0x736378))
        ReadControlRecords(reinterpret_cast<const BYTE*>(0x78DAA8), keyboardSeat, current);
    pauseInput.Sample(owner, current);
}

ControlState* __cdecl Route(ControlState* stock, int port, ControlState** old) {
    auto race = SplitCoordinator();
    if (!race || (*race != 4 && *race != 7 && *race != 11)) {
        if (active) {
            camera_end_input();
            current[0] = current[1] = {};
            pauseInput = {};
            active = false;
        }
        return stock;
    }
    if (port == 0) {
        if (!active) logger("Split race: using per-device control settings");
        Sample(PauseOwner(race));
        active = true;
    }
    if (port < 0 || port >= 2) return stock;
    *old = &previous[port];
    return &current[port];
}

// Multiple human drivers may submit a pause in one dispatch. Race event 5
// is queued, so the owner cannot be read back from the coordinator until
// after dispatch. Keep the first request, exactly as the menu expects.
void __stdcall QueuePause(int* race, int event, int port) {
    if (race && race == SplitCoordinator() && (*race == 4 || *race == 7 || *race == 11)) {
        int owner = PauseOwner(race);
        if ((owner >= 0 && owner != port) || !pauseInput.AcceptRequest(port)) return;
    }
    reinterpret_cast<void (__stdcall*)(int*, int, int)>(0x421C00)(race, event, port);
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
