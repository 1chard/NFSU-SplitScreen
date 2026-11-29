#include "SplitMenu.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {
// The PC Accept dispatcher omits the console Multiplayer button. All the other
// buttons continue through its existing switch. Mode 4 enters local quick race.
uintptr_t continueAccept = 0x4B33E0;
uintptr_t openRaceModes = 0x4B34F3;
uintptr_t playRowAnimation = 0x4F6C30;

// The end-of-intro message puts each button into Idle before highlighting
// the current selection. Its PC list omits Multiplayer. Reuse QuickRace's
// package (ESI), script and restart flag on this same notification.
__declspec(naked) void InitializeSplitRow() {
    __asm {
        push eax
        push [esp+0Ch]
        push [esp+0Ch]
        mov eax, 011793157h
        call dword ptr [playRowAnimation]
        add esp, 8
        pop eax
        jmp dword ptr [playRowAnimation]
    }
}

__declspec(naked) void AcceptMainMenu() {
    __asm {
        cmp eax, 011793157h
        jne stock
        mov dword ptr ds:[00777B4Ch], 4
        jmp dword ptr [openRaceModes]
    stock:
        cmp eax, 0A936C3A2h
        jmp dword ptr [continueAccept]
    }
}
}

bool InstallSplitMenu(PadLog log) {
    auto site = reinterpret_cast<BYTE*>(0x4B33DB);
    auto idle = reinterpret_cast<BYTE*>(0x4B3325);
    const BYTE expected[] = {0x3D, 0xA2, 0xC3, 0x36, 0xA9};
    const BYTE expectedIdle[] = {0xE8, 0x06, 0x39, 0x04, 0x00};
    if (memcmp(site, expected, sizeof(expected)) || memcmp(idle, expectedIdle, sizeof(expectedIdle))) {
        log("Split-Screen menu: incompatible main menu handlers");
        return false;
    }
    DWORD old;
    const size_t length = 0x4B33E0 - 0x4B3325;
    if (!VirtualProtect(idle, length, PAGE_EXECUTE_READWRITE, &old)) return false;
    const auto displacement = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&AcceptMainMenu) -
                                                      reinterpret_cast<uintptr_t>(site + 5));
    site[0] = 0xE9;
    memcpy(site + 1, &displacement, sizeof(displacement));
    const auto idleOffset = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&InitializeSplitRow) -
                                                  reinterpret_cast<uintptr_t>(idle + 5));
    memcpy(idle + 1, &idleOffset, sizeof(idleOffset));
    FlushInstructionCache(GetCurrentProcess(), idle, length);
    VirtualProtect(idle, length, old, &old);
    return true;
}
