#include "GameRumble.h"
#include "FourPlayersRace.h"
#include "SplitMenu.h"
#include <algorithm>
#include <cstring>

namespace {
int rumbleStrength = 100;
int supportedPorts = 2;
bool updateInstalled;
PadLog rumbleLog;

struct CurvePoint { float time, value; };
struct Curve { CurvePoint* points; int count; };
struct MotorChannel {
    const Curve* effects[3];
    float elapsed[3], gains[3];
    BYTE priorities[3], padding;
    int value, previous;
};
static_assert(sizeof(MotorChannel) == 0x30 && offsetof(MotorChannel, value) == 0x28);
MotorChannel extraChannels[2][2]{};
// The suspension effect updates its curve's first sample in place. Give
// P3/P4 their own points so an update cannot change another car's pulse.
CurvePoint extraPoints[2][3];
Curve extraCurves[2] = {{extraPoints[0], 3}, {extraPoints[1], 3}};

// The effect writer at 0x574E07 addresses two 0x60-byte motor banks using
// the unchecked port in ESI. Extra local drivers must never index past them.
__declspec(naked) void QueueNativeRumble() {
    __asm {
        cmp esi, supportedPorts
        jae noMotor
        push edi
        mov edi, dword ptr ds:[0077A920h]
        push 00574D97h
        ret
    noMotor:
        ret
    }
}

__declspec(naked) void MotorBank() {
    __asm {
        cmp esi, 2
        jb native
        lea edi, [edi + extraChannels - 0C0h]
        ret
    native:
        add edi, 0073B158h
        ret
    }
}

__declspec(naked) void SuspensionCurve() {
    __asm {
        cmp esi, 2
        jb native
        cmp esi, 4
        jae fallback
        lea eax, [esi * 8 + extraCurves - 10h]
        ret
    native:
        lea eax, [esi * 8 + 00704548h]
        ret
    fallback:
        mov eax, 00704550h
        ret
    }
}

void AdvanceExtraMotors() {
    static bool wasActive;
    const bool active = supportedPorts == 4 && FourPlayersActive();
    if (active) {
        const float delta = *reinterpret_cast<const float*>(0x73AD38);
        for (auto& pair : extraChannels) {
            for (auto& channel : pair) {
                auto motorChannel = &channel;
                __asm {
                    mov edi, motorChannel
                    push delta
                    mov eax, 00574CF0h
                    call eax
                }
            }
        }
    } else if (wasActive) {
        std::memset(extraChannels, 0, sizeof(extraChannels));
    }
    wasActive = active;
}

void EnableProfileDefaults(PadLog log) {
    auto site = reinterpret_cast<BYTE*>(0x4AA2A9);
    // The profile initializer writes CL (0) to the two feedback bytes.
    // Use AL (1) here and let the normal profile load and menu toggle run.
    const BYTE expected[] = {0x88,0x8E,0xAC,0,0,0,0x89,0x8E,0xB0,0,0,0,0x88,0x8E,0xB4,0,0,0};
    if (std::memcmp(site, expected, sizeof expected)) {
        log("Unsupported rumble profile defaults");
        return;
    }
    DWORD previous, ignored;
    if (!VirtualProtect(site, sizeof expected, PAGE_EXECUTE_READWRITE, &previous)) return;
    site[1] = site[13] = 0x86;
    FlushInstructionCache(GetCurrentProcess(), site, sizeof expected);
    VirtualProtect(site, sizeof expected, previous, &ignored);
}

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
    const bool four = supportedPorts == 4 && FourPlayersActive();
    const int locals = !racing ? 0 : four ? static_cast<int>(SelectedSplitPlayers()) : std::clamp(*reinterpret_cast<const int*>(0x7361C4), 0, 2);
    XINPUT_VIBRATION motors[4]{};
    for (int seat = 0; seat < locals; ++seat) {
        const auto player = four ? static_cast<const BYTE*>(FourPlayerAt(seat))
                                 : reinterpret_cast<const BYTE* const*>(0x7361BC)[seat];
        int value = 0;
        if (player && player[0x21]) {  // the native per-player Feedback setting
            const auto port = *reinterpret_cast<const unsigned*>(player + 8);
            if (port < 2) value = *reinterpret_cast<const int*>(0x73B180 + port * 0x60);
            else if (four && port < 4) value = extraChannels[port - 2][0].value;
        }
        // The console pad uses the same curve for both actuators; the small
        // motor is binary. Send the current value even during steady effects.
        motors[seat] = {
            static_cast<WORD>(value * 257 * rumbleStrength / 100),
            static_cast<WORD>(value > 128 ? 65535 * rumbleStrength / 100 : 0)
        };
    }
    SetRaceRumble(locals, motors);
}

void __cdecl UpdateRumble() {
    reinterpret_cast<void (__cdecl*)()>(0x574EB0)();
    AdvanceExtraMotors();
    SendMotors();
}
}

bool GuardExtraRumblePorts() {
    auto site = reinterpret_cast<BYTE*>(0x574D90);
    const BYTE expected[] = {0x57,0x8B,0x3D,0x20,0xA9,0x77,0x00};
    DWORD old, ignored;
    if (std::memcmp(site, expected, sizeof expected) ||
        !VirtualProtect(site, sizeof expected, PAGE_EXECUTE_READWRITE, &old)) return false;
    const DWORD offset = reinterpret_cast<DWORD>(&QueueNativeRumble) - reinterpret_cast<DWORD>(site + 5);
    site[0] = 0xE9;
    std::memcpy(site + 1, &offset, sizeof offset);
    site[5] = site[6] = 0x90;
    FlushInstructionCache(GetCurrentProcess(), site, sizeof expected);
    VirtualProtect(site, sizeof expected, old, &ignored);

    // Leave the two-port guard working if another mod owns either of the
    // optional four-player hook points or the game update was unavailable.
    auto bank = reinterpret_cast<BYTE*>(0x574E07);
    auto curve = reinterpret_cast<BYTE*>(0x4293D0);
    const BYTE bankCode[] = {0x81,0xC7,0x58,0xB1,0x73,0};
    const BYTE curveCode[] = {0xB8,0x48,0x45,0x70,0,0x74,0x05,0xB8,0x50,0x45,0x70,0};
    auto original = reinterpret_cast<const Curve*>(0x704548);
    if (!updateInstalled || std::memcmp(bank, bankCode, sizeof bankCode) ||
        std::memcmp(curve, curveCode, sizeof curveCode) || original[0].count != 3 ||
        original[1].count != 3 || !original[0].points || !original[1].points) {
        if (rumbleLog) rumbleLog("Four-player rumble unavailable; using the native two motor banks");
        return true;
    }
    DWORD bankProtection, curveProtection;
    if (!VirtualProtect(bank, sizeof bankCode, PAGE_EXECUTE_READWRITE, &bankProtection)) return true;
    if (!VirtualProtect(curve, sizeof curveCode, PAGE_EXECUTE_READWRITE, &curveProtection)) {
        VirtualProtect(bank, sizeof bankCode, bankProtection, &ignored);
        return true;
    }
    for (int i = 0; i < 2; ++i) std::memcpy(extraPoints[i], original[i].points, sizeof(extraPoints[i]));
    const auto replace = [](BYTE* address, size_t size, void (*target)()) {
        const DWORD offset = reinterpret_cast<DWORD>(target) - reinterpret_cast<DWORD>(address + 5);
        address[0] = 0xE8;
        std::memcpy(address + 1, &offset, sizeof(offset));
        std::memset(address + 5, 0x90, size - 5);
        FlushInstructionCache(GetCurrentProcess(), address, size);
    };
    replace(bank, sizeof bankCode, MotorBank);
    replace(curve, sizeof curveCode, SuspensionCurve);
    VirtualProtect(curve, sizeof curveCode, curveProtection, &ignored);
    VirtualProtect(bank, sizeof bankCode, bankProtection, &ignored);
    supportedPorts = 4;
    if (rumbleLog) rumbleLog("Four independent gamepad motor banks ready");
    return true;
}

bool InstallGameRumble(PadLog log, bool enabledByDefault, int strength) {
    rumbleLog = log;
    auto call = reinterpret_cast<BYTE*>(0x4479FC);
    const BYTE expected[] = {0x81,0xFF,0x18,0xB2,0x73,0x00,0x7C,0xE7,0xE8,0xAF,0xD4,0x12,0x00};
    if (std::memcmp(call - 8, expected, sizeof expected)) {
        log("Unsupported game rumble update");
        return false;
    }
    DWORD previous;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &previous)) return false;
    rumbleStrength = std::clamp(strength, 0, 100);
    DWORD relative = reinterpret_cast<DWORD>(&UpdateRumble) - reinterpret_cast<DWORD>(call + 5);
    std::memcpy(call + 1, &relative, sizeof relative);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    DWORD ignored;
    VirtualProtect(call, 5, previous, &ignored);
    updateInstalled = true;
    if (enabledByDefault) EnableProfileDefaults(log);
    log("Game rumble installed for both local ports");
    return true;
}
