#include "DualSense.cpp"

const char* SonyDisplayName(int index) {
    if (DsIsDs4(index)) return "DualShock 4";
    return g_slot[index].edge ? "DualSense Edge" : "DualSense";
}
