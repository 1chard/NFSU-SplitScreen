#include "DualSense.cpp"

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
