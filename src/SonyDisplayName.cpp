#include "DualSense.cpp"

namespace {
void InitializeSonyLights() {
    // The HID setup report releases the controller's startup blue. Set the
    // color for the first normal report before the hotplug thread opens pads.
    for (auto& pad : g_slot) pad.want.rgb[2] = 64;
}
}

void StartSonyPads(DsLogFn log) {
    InitializeSonyLights();
    DsInstall(true, -1, log);
}

void SetSonyPlayerLights(int index, int seat) {
    auto& pad = g_slot[index];
    EnterCriticalSection(&pad.cs);
    // Keep a soft blue before assignment. P2 uses amber to distinguish it
    // from P1 even on controllers that only have a lightbar.
    pad.want.rgb[0] = seat == 1 ? 96 : 0;
    pad.want.rgb[1] = seat == 1 ? 48 : 0;
    pad.want.rgb[2] = seat == 1 ? 0 : 64;
    pad.want.playerLeds = seat == 0 ? 0x04 : seat == 1 ? 0x0A : 0;
    LeaveCriticalSection(&pad.cs);
    SetEvent(pad.wake);
}

void SetSonyMotors(int index, BYTE low, BYTE high) {
    auto& pad = g_slot[index];
    EnterCriticalSection(&pad.cs);
    bool changed = pad.want.largeMotor != low || pad.want.smallMotor != high;
    pad.want.largeMotor = low;
    pad.want.smallMotor = high;
    LeaveCriticalSection(&pad.cs);
    if (changed) SetEvent(pad.wake);
}

const char* SonyDisplayName(int index) {
    if (DsIsDs4(index)) return "DualShock 4";
    return g_slot[index].edge ? "DualSense Edge" : "DualSense";
}
