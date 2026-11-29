#include "XInputDevices.h"
#include "DualSense.h"
#include "XboxWgi.h"
#include <cstring>

// Model hotplug deterministically without depending on the developer's pads.
bool xbox, sony, ds4;
bool WgiInstall(WgiLogFn) { return true; }
bool WgiLive() { return true; }
bool WgiHasTriggers(int) { return false; }
bool ReadWgiDisplayName(int, char*, size_t) { return false; }
bool WgiReadPad(int i, WgiPadState*) { return i == 0 && xbox; }
bool DsInstall(bool, int, DsLogFn) { return true; }
const char* SonyDisplayName(int) { return ds4 ? "DualShock 4" : "DualSense"; }
bool DsState(int i, DsPadState*, DsExtra*) { return i == 0 && sony; }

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
    xbox = true;
    if (!HasLabel(0, "DualSense") || !HasLabel(1, "Xbox 360")) return 4;
    sony = false;
    if (!HasLabel(0, "") || !HasLabel(1, "Xbox 360")) return 5;
    ds4 = sony = true;
    if (!HasLabel(0, "DualShock 4") || !HasLabel(1, "Xbox 360")) return 6;
    xbox = sony = false;
    if (!HasLabel(0, "") || !HasLabel(1, "")) return 7;
    xbox = true;
    return HasLabel(0, "Xbox 360") && HasLabel(1, "") ? 0 : 8;
}
