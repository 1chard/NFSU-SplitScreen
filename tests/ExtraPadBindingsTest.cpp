#include "ExtraPadBindings.h"
#include <array>
#include <cstdlib>
#include <string>
#include <filesystem>

// These game-only paths must never be called when loading a persisted profile.
int VirtualPadSlot(int) { std::abort(); }
int SplitSeatPadSlot(int) { std::abort(); }
int SoloSplitPadSlot() { std::abort(); }

int main() {
    const auto root = std::filesystem::temp_directory_path() / (L"NFSU-pad-bindings-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(root);
    const auto ini = root / L"mod.ini";
    InitExtraPadBindings(ini.c_str(), 3, nullptr);
    auto check = [&] {
        std::array<BYTE, 0x270> record{};
        for (int slot = 2; slot <= 4; ++slot) {
            record[0x18] = static_cast<BYTE>(slot + 1);
            record[0x98] = static_cast<BYTE>(slot + 13);
            record[0x248] = static_cast<BYTE>(4 * slot);
            record[0x265] = 1;
            if (!SavePadBindings(slot, record.data())) return false;
        }
        InitExtraPadBindings(ini.c_str(), 3, nullptr);
        for (int slot = 4; slot >= 2; --slot) {
            record.fill(0xAC);
            LoadPadBindings(slot, record.data());
            if (record[0x18] != slot + 1 || record[0x98] != slot + 13 ||
                record[0x248] != 4 * slot || record[0x265] != 1) return false;
            // Live state, GUID, capture mode, DI device and POV count belong to the host.
            if (record[8] != 0xAC || record[0x118] != 0xAC || record[0x130] != 0xAC ||
                record[0x23C] != 0xAC || record[0x26C] != 0xAC) return false;
        }
        return !SavePadBindings(1, record.data()) && !SavePadBindings(5, record.data());
    };
    bool passed = check();
    std::filesystem::remove(root / L"mod.controllers.ini");
    std::filesystem::remove(root);
    return passed ? 0 : 1;
}
