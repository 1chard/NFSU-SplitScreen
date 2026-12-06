#include "XInputDevices.h"
#include "DualSense.h"
#include "XboxWgi.h"
#include <cstring>

// Model hotplug deterministically without depending on the developer's pads.
bool xbox, sony, ds4;
WORD xboxButtons, sonyButtons;
int sonyLightSeat = -1;
void SetSonyPlayerLights(int, int seat) { sonyLightSeat = seat; }
SHORT xboxStick;
int xboxMotorSlot = -1, sonyMotorSlot = -1;
float xboxLow, xboxHigh;
BYTE sonyLow, sonyHigh;
void WgiSetVibration(int slot, float low, float high, float, float) {
    xboxMotorSlot = slot;
    xboxLow = low;
    xboxHigh = high;
}
void SetSonyMotors(int slot, BYTE low, BYTE high) {
    sonyMotorSlot = slot;
    sonyLow = low;
    sonyHigh = high;
}
bool WgiInstall(WgiLogFn) { return true; }
bool WgiLive() { return true; }
bool WgiHasTriggers(int) { return false; }
bool ReadWgiDisplayName(int, char*, size_t) { return false; }
bool WgiReadPad(int i, WgiPadState* state) {
    state->buttons = xboxButtons;
    state->thumbLX = xboxStick;
    return i == 0 && xbox;
}
void StartSonyPads(DsLogFn) {}
const char* SonyDisplayName(int) { return ds4 ? "DualShock 4" : "DualSense"; }
bool DsState(int i, DsPadState* state, DsExtra*) {
    state->buttons = sonyButtons;
    return i == 0 && sony;
}

void Log(const char*, ...) {}
bool HasLabel(int slot, const char* expected) {
    char label[15] = {};
    return GetSplitPadName(slot, label, sizeof(label)) == (*expected != 0) &&
           std::strcmp(label, expected) == 0;
}

int main() {
    void* import = reinterpret_cast<void*>(&Log);
    if (!InstallXInputDevices(reinterpret_cast<uintptr_t>(&import), true, Log)) return 1;
    if (!HasLabel(0, "") || !HasLabel(1, "")) return 2;
    sony = true;
    if (!HasLabel(0, "DualSense") || !HasLabel(1, "")) return 3;
    if (sonyLightSeat != 0) return 21;
    xbox = true;
    if (!HasLabel(0, "DualSense") || !HasLabel(1, "Xbox 360")) return 4;
    const XINPUT_VIBRATION split[4] = {{65535, 32768}, {0, 65535}};
    SetRaceRumble(2, split);
    if (sonyMotorSlot != 0 || sonyLow != 255 || sonyHigh != 128) return 9;
    if (xboxMotorSlot != 0 || xboxLow != 0 || xboxHigh != 1) return 10;

    const XINPUT_VIBRATION solo[4] = {{65535, 0}};
    XINPUT_STATE pad{};
    sonyButtons = XINPUT_GAMEPAD_B;
    ReadSplitPad(0, &pad);
    SetRaceRumble(1, solo);
    if (sonyLow != 255 || sonyHigh || xboxLow || xboxHigh) return 15;

    // The second pad takes over while the first button stays held.
    xboxButtons = XINPUT_GAMEPAD_A;
    ReadSplitPad(1, &pad);
    SetRaceRumble(1, solo);
    if (sonyLow || sonyHigh || xboxLow != 1 || xboxHigh) return 16;

    sonyButtons |= XINPUT_GAMEPAD_X;
    xboxStick = 2000;
    ReadSplitPad(0, &pad);
    SetRaceRumble(1, solo);
    if (sonyLow != 255 || xboxLow || xboxHigh) return 17;
    xboxStick = 2400;  // Idle drift and a held button do not take over.
    ReadSplitPad(1, &pad);
    SetRaceRumble(1, solo);
    if (sonyLow != 255 || xboxLow || xboxHigh) return 18;
    xboxStick = 20000;
    ReadSplitPad(1, &pad);
    SetRaceRumble(1, solo);
    if (sonyLow || xboxLow != 1 || xboxHigh) return 19;

    // Split-screen still routes physical pads by their assigned slots.
    SetRaceRumble(2, split);
    if (sonyLow != 255 || sonyHigh != 128 || xboxLow || xboxHigh != 1) return 20;

    sony = false;
    if (!ReadSplitPad(0, &pad) || pad.Gamepad.wButtons != xboxButtons || ReadSplitPad(1, &pad)) return 5;
    if (sonyLow || sonyHigh || xboxHigh != 1) return 11;
    if (sonyLightSeat != -1) return 22;
    SetRaceRumble(1, solo);
    if (xboxLow != 1 || xboxHigh != 0) return 12;
    SetRaceRumble(2, split);
    if (xboxLow != 1 || xboxHigh != 32768 / 65535.0f) return 13;
    const XINPUT_VIBRATION stop[4]{};
    SetRaceRumble(0, stop);
    if (xboxLow || xboxHigh) return 14;
    ds4 = sony = true;
    if (!HasLabel(1, "DualShock 4") || !HasLabel(0, "Xbox 360")) return 6;
    xbox = sony = false;
    if (!HasLabel(0, "") || !HasLabel(1, "")) return 7;
    xbox = true;
    if (!HasLabel(1, "") || !HasLabel(0, "Xbox 360")) return 8;
    ds4 = false;
    sony = true;
    if (!HasLabel(1, "DualSense") || sonyLightSeat != 1) return 23;
    sonyButtons = XINPUT_GAMEPAD_START;
    BeginSplitJoin();
    if (PollSplitJoin(0, true) || PollSplitJoin(0, true)) return 24;
    sonyButtons = 0;
    PollSplitJoin(0, true);
    sonyButtons = XINPUT_GAMEPAD_START;
    if (PollSplitJoin(0, true) != 1 || sonyLightSeat != 0) return 25;
    sonyButtons = XINPUT_GAMEPAD_B;
    if (PollSplitJoin(1, true)) return 33;
    xboxButtons = XINPUT_GAMEPAD_B;
    if (PollSplitJoin(1, true) != -1) return 34;
    xboxButtons = 0;
    sonyButtons = 0;
    PollSplitJoin(1, true);
    sonyButtons = XINPUT_GAMEPAD_START;
    if (PollSplitJoin(1, true)) return 26;
    xboxButtons = XINPUT_GAMEPAD_START;
    if (PollSplitJoin(1, true) != 1) return 27;
    sonyButtons = XINPUT_GAMEPAD_X;
    xboxButtons = XINPUT_GAMEPAD_Y;
    if (!ReadSplitPad(0, &pad) || pad.Gamepad.wButtons != sonyButtons ||
        !ReadSplitPad(1, &pad) || pad.Gamepad.wButtons != xboxButtons) return 28;
    SetRaceRumble(2, split);
    if (sonyLow != 255 || xboxHigh != 1) return 29;
    for (int index = 0; index < 2; ++index)
        XPadSetVirtual(index, true, 0, 0, 0, 0, 0, 0, 0);
    Sleep(260); // Allow the normal hotplug scan to discover both idle pads.
    PollSplitJoin(2, true);
    XPadSetVirtual(1, true, XINPUT_GAMEPAD_START, 0, 0, 0, 0, 0, 0);
    if (PollSplitJoin(2, true) != 1 || PollSplitJoin(3, true)) return 30;
    XPadSetVirtual(0, true, XINPUT_GAMEPAD_START, 0, 0, 0, 0, 0, 0);
    if (PollSplitJoin(3, true) != 1) return 31;
    XPadSetVirtual(1, true, XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0);
    if (!ReadSplitPad(2, &pad) || pad.Gamepad.wButtons != XINPUT_GAMEPAD_A ||
        !ReadSplitPad(3, &pad) || pad.Gamepad.wButtons != XINPUT_GAMEPAD_START) return 32;
    if (SplitSeatPadSlot(2) != 3 || SplitSeatPadSlot(3) != 2) return 35;
    EndSplitJoin();
    if (SplitSeatPadSlot(2) != 2 || !ReadPhysicalSplitPad(3, &pad) ||
        pad.Gamepad.wButtons != XINPUT_GAMEPAD_A) return 36;
    if (!HasLabel(1, "DualSense") || !HasLabel(0, "Xbox 360")) return 37;
    return 0;
}
