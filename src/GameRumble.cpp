#include "GameRumble.h"
#include <cstring>

namespace {
// PC 1.4 still runs the console's force-feedback curves every frame.
// 0x574D90 queues an effect for the player's port; 0x574CF0 advances each
// 0x30-byte channel and clamps its output at +0x28 to the range 0..255.
void SendMotors() {
    const auto race = *reinterpret_cast<const int* const*>(0x7361F0);
    bool racing = *reinterpret_cast<const int*>(0x77A920) == 6 && race && *race == 4;
    if (racing) {
        DWORD foreground = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
        racing = foreground == GetCurrentProcessId();
    }
    const int locals = racing ? *reinterpret_cast<const int*>(0x7361C4) : 0;
    XINPUT_VIBRATION motors[2]{};
    for (int seat = 0; seat < 2; ++seat) {
        const auto player = seat < locals ? reinterpret_cast<const BYTE* const*>(0x7361BC)[seat] : nullptr;
        int value = 0;
        if (player && player[0x21]) {  // the native per-player Feedback setting
            const auto port = *reinterpret_cast<const unsigned*>(player + 8);
            if (port < 2) value = *reinterpret_cast<const int*>(0x73B180 + port * 0x60);
        }
        // The console pad uses the same curve for both actuators; the small
        // motor is binary. Send the current value even during steady effects.
        motors[seat] = {static_cast<WORD>(value * 257), static_cast<WORD>(value > 128 ? 65535 : 0)};
    }
    SetRaceRumble(locals, motors);
}

void __cdecl UpdateRumble() {
    reinterpret_cast<void (__cdecl*)()>(0x574EB0)();
    SendMotors();
}
}

bool InstallGameRumble(PadLog log) {
    auto call = reinterpret_cast<BYTE*>(0x4479FC);
    const BYTE expected[] = {0x81,0xFF,0x18,0xB2,0x73,0x00,0x7C,0xE7,0xE8,0xAF,0xD4,0x12,0x00};
    if (std::memcmp(call - 8, expected, sizeof expected)) {
        log("Unsupported game rumble update");
        return false;
    }
    DWORD previous;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &previous)) return false;
    DWORD relative = reinterpret_cast<DWORD>(&UpdateRumble) - reinterpret_cast<DWORD>(call + 5);
    std::memcpy(call + 1, &relative, sizeof relative);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    DWORD ignored;
    VirtualProtect(call, 5, previous, &ignored);
    log("Game rumble installed for both local ports");
    return true;
}
