#include "ExtraPadBindings.h"
#include "ControlTabs.h"
#include "ControllerPresetMap.h"
#include <cstring>
#include <cwchar>
#include <string>

namespace {
constexpr size_t recordSize = 0x270;
constexpr size_t tableOffset = 0x18, axisOffset = 0x244;
struct Bindings {
    BYTE tables[0x100];
    BYTE axes[0x25];
};
constexpr const wchar_t* sections[] = {L"Controller3", L"Controller4", L"Controller5"};
std::wstring iniPath;
int defaultPreset;
PadLog logger;
struct Slot {
    Bindings data{};
    bool loaded = false;
    bool dirty = false;
} slots[3];

void ReadRecord(Bindings& bindings, const BYTE* record) {
    std::memcpy(bindings.tables, record + tableOffset, sizeof bindings.tables);
    std::memcpy(bindings.axes, record + axisOffset, sizeof bindings.axes);
}

void WriteRecord(const Bindings& bindings, BYTE* record) {
    std::memcpy(record + tableOffset, bindings.tables, sizeof bindings.tables);
    std::memcpy(record + axisOffset, bindings.axes, sizeof bindings.axes);
}

bool ValidAxes(const Bindings& bindings) {
    // The decoder indexes DIJOYSTATE2 directly with each enabled axis offset.
    for (int axis = 0; axis < 4; ++axis) {
        int offset;
        std::memcpy(&offset, bindings.axes + axis * sizeof(int), sizeof offset);
        if (bindings.axes[0x20 + axis] && (offset < 0 || offset > 28 || offset % 4)) return false;
    }
    return true;
}

void NativePoll(BYTE* record) {
    __asm {
        mov esi, record
        mov eax, 004070A0h
        call eax
    }
}

BYTE* FindNativeRecord(int slot) {
    for (int i = 0; i < 6; ++i) {
        auto row = reinterpret_cast<BYTE*>(0x78DAA8) + i * recordSize;
        const int type = *reinterpret_cast<const int*>(row + 0x134);
        if (type >= 0x14 && type <= 0x16 &&
            VirtualPadSlot(*reinterpret_cast<const int*>(row + 0x130)) == slot) return row;
    }
    return nullptr;
}
}

void InitExtraPadBindings(const wchar_t* modIni, int preset, PadLog log) {
    for (auto& slot : slots) slot = {};
    iniPath = modIni;
    auto extension = iniPath.rfind(L'.');
    if (extension != std::wstring::npos) iniPath.resize(extension);
    iniPath += L".controllers.ini";
    defaultPreset = preset;
    logger = log;
}

void LoadPadBindings(int slot, void* record) {
    if (slot < 2 || slot > 4 || !record) return;
    auto index = slot - 2;
    auto& store = slots[index];
    if (!store.loaded) {
        if (!GetPrivateProfileStructW(sections[index], L"BindingsV1", &store.data,
                                      sizeof store.data, iniPath.c_str()) || !ValidAxes(store.data)) {
            alignas(4) BYTE defaults[recordSize];
            std::memcpy(defaults, record, sizeof defaults);
            // Start with a clean table even for actions not touched by the native defaults.
            WriteRecord({}, defaults);
            reinterpret_cast<void(__stdcall*)(void*)>(0x4060A0)(defaults);
            ApplyControllerPreset(defaults, defaultPreset);
            ReadRecord(store.data, defaults);
        }
        store.loaded = true;
    }
    WriteRecord(store.data, static_cast<BYTE*>(record));
}

bool SavePadBindings(int slot, const void* record) {
    if (slot < 2 || slot > 4 || !record) return false;
    const int index = slot - 2;
    auto& store = slots[index];
    Bindings edited{};
    ReadRecord(edited, static_cast<const BYTE*>(record));
    if (store.loaded && !store.dirty && !std::memcmp(&edited, &store.data, sizeof edited)) return true;
    store.loaded = true;
    store.data = edited;
    store.dirty = !WritePrivateProfileStructW(sections[index], L"BindingsV1", &store.data,
                                              sizeof store.data, iniPath.c_str());
    if (store.dirty && logger) logger("Controller %d bindings could not be saved (%lu)", slot + 1, GetLastError());
    return !store.dirty;
}

void CopyPhysicalPadBindings(int slot, void* record) {
    if (slot >= 2) {
        LoadPadBindings(slot, record);
    } else if (slot >= 0) {
        if (auto source = FindNativeRecord(slot)) {
            Bindings bindings;
            ReadRecord(bindings, source);
            WriteRecord(bindings, static_cast<BYTE*>(record));
        }
    }
}

void PollPhysicalPadRecord(void* ptr) {
    auto record = static_cast<BYTE*>(ptr);
    const int type = *reinterpret_cast<const int*>(record + 0x134);
    // Menus use the native record, which also hosts the active Controls editor.
    if (*reinterpret_cast<const int*>(0x77A920) == 6 && type >= 0x14 && type <= 0x16) {
        const int index = *reinterpret_cast<const int*>(record + 0x130);
        const int alias = VirtualPadSlot(index);
        if (alias >= 0) {
            const bool split = *reinterpret_cast<const int*>(0x78A320) == 2;
            const int physical = split ? SplitSeatPadSlot(alias) : (alias == 0 ? SoloSplitPadSlot() : -1);
            if (physical >= 0 && physical != alias) {
                alignas(4) BYTE mapped[recordSize];
                std::memcpy(mapped, record, sizeof mapped);
                CopyPhysicalPadBindings(physical, mapped);
                NativePoll(mapped);
                std::memcpy(record + 8, mapped + 8, 12);
                return;
            }
        }
    }
    NativePoll(record);
}
