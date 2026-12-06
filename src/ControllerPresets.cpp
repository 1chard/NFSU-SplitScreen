#include "ControllerPresets.h"
#include "ControllerPresetMap.h"
#include "ControlTabs.h"
#include "ExtraPadBindings.h"
#include <cstring>

namespace {
int defaultPreset;
constexpr uintptr_t nativeDefaults = 0x4060A0;
constexpr uintptr_t readNativeInput = 0x4070A0;

void __stdcall MigratePreset(void* record) {
    if (ControllerPreset::Signs(record)[ControllerPreset::gas] != 2) return;
    const auto bytes = static_cast<const BYTE*>(record);
    const int index = *reinterpret_cast<const int*>(bytes + 0x130);
    if (VirtualPadSlot(index) >= 0) RemoveLegacyPresetStickPedals(record);
}

__declspec(naked) void ReadPresetInput() {
    __asm {
        pushad
        push esi
        call MigratePreset
        popad
        push esi
        call PollPhysicalPadRecord
        add esp, 4
        ret
    }
}

void __stdcall SetDefaults(void* record) {
    reinterpret_cast<void (__stdcall*)(void*)>(nativeDefaults)(record);
    const auto bytes = static_cast<const BYTE*>(record);
    int index;
    std::memcpy(&index, bytes + 0x130, sizeof(index));
    // At initial attachment U1 sets the device type after generating defaults.
    if (VirtualPadSlot(index) >= 0) ApplyControllerPreset(record, defaultPreset);
}

bool Calls(const BYTE* site, uintptr_t expected) {
    int32_t delta;
    std::memcpy(&delta, site + 1, sizeof(delta));
    return site[0] == 0xE8 && reinterpret_cast<uintptr_t>(site + 5) + delta == expected;
}
}

bool InstallControllerPresets(int preset, PadLog log) {
    if (preset < 0 || preset > 3) {
        log("Unsupported DefaultControllerPreset %d: using the game's defaults", preset);
        preset = 0;
    }
    struct Hook { BYTE* site; uintptr_t expected, target; };
    const Hook hooks[] = {
        // Remove the old Type 1 stick binding even if presets are now disabled.
        {reinterpret_cast<BYTE*>(0x4065A8), readNativeInput, reinterpret_cast<uintptr_t>(&ReadPresetInput)},
        // Fallback when no GUID mapping was loaded, and Restore Defaults.
        {reinterpret_cast<BYTE*>(0x406437), nativeDefaults, reinterpret_cast<uintptr_t>(&SetDefaults)},
        {reinterpret_cast<BYTE*>(0x414978), nativeDefaults, reinterpret_cast<uintptr_t>(&SetDefaults)}
    };
    const int count = preset ? 3 : 1;
    for (int i = 0; i < count; ++i) {
        if (!Calls(hooks[i].site, hooks[i].expected)) {
            log("Controller presets: unsupported input code at %p", hooks[i].site);
            return false;
        }
    }
    DWORD old[3];
    DWORD ignored;
    for (int i = 0; i < count; ++i) {
        if (VirtualProtect(hooks[i].site, 5, PAGE_EXECUTE_READWRITE, &old[i])) continue;
        while (i > 0) {
            --i;
            VirtualProtect(hooks[i].site, 5, old[i], &ignored);
        }
        return false;
    }
    defaultPreset = preset;
    for (int i = 0; i < count; ++i) {
        const auto& hook = hooks[i];
        const uintptr_t delta = hook.target - reinterpret_cast<uintptr_t>(hook.site + 5);
        std::memcpy(hook.site + 1, &delta, sizeof(delta));
        FlushInstructionCache(GetCurrentProcess(), hook.site, 5);
    }
    // Several hooks can share the same page, so restore protections in reverse.
    for (int i = count - 1; i >= 0; --i) {
        VirtualProtect(hooks[i].site, 5, old[i], &ignored);
    }
    log("Controller defaults preset %d available for both gamepad tabs", preset);
    return true;
}
