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
unsigned selectedPlayers = 2;
bool selectionEnabled = false;

// ModeSelect owns seven vertically arranged buttons. Its constructor disables
// all seven, then enables one for each available race mode. The first spare
// button already has the correct focus animation, hit box and navigation.
constexpr unsigned firstModeHash = 0x6C5F0734; // Mode_1
using MenuEvent = void (__thiscall*)(BYTE*, unsigned, BYTE*, void*, void*);
const auto stockModeEvent = reinterpret_cast<MenuEvent>(0x4B7A90);
BYTE* playerRow;
BYTE* rowOwner;
bool playerRowFocused;
int heldDirection;

BYTE* ModePackage(const char* name) {
    BYTE* result;
    __asm {
        mov eax, name
        mov edx, 004F65D0h
        call edx
        mov result, eax
    }
    return result;
}

void SetCaption(BYTE* object, const char* caption) {
    if (!object || *reinterpret_cast<unsigned*>(object + 0x18) != 2) return;
    reinterpret_cast<void (__stdcall*)(void*, const char*)>(0x41F060)(object, caption);
    *reinterpret_cast<unsigned*>(object + 0x1C) |= 0x400002;
}

void DrawPlayerCount() {
    const char* captions[] = {"PLAYERS    < 2 >", "PLAYERS    < 3 >", "PLAYERS    < 4 >"};
    SetCaption(playerRow, captions[selectedPlayers - 2]);
}

// The race-mode list only routes vertical navigation to its buttons. Sample
// horizontal input on the screen tick, once per press, while this row owns focus.
int PlayerDirection() {
    XINPUT_STATE state{};
    ReadPhysicalSplitPad(SoloSplitPadSlot(), &state);
    const auto& pad = state.Gamepad;
    bool left = (pad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) || pad.sThumbLX < -16000;
    bool right = (pad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) || pad.sThumbLX > 16000;
    DWORD foreground = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
    if (foreground == GetCurrentProcessId()) {
        left |= (GetAsyncKeyState(VK_LEFT) & 0x8000) != 0;
        right |= (GetAsyncKeyState(VK_RIGHT) & 0x8000) != 0;
    }
    return int(right) - int(left);
}

void AddPlayerRow(BYTE* screen) {
    playerRow = nullptr;
    rowOwner = nullptr;
    playerRowFocused = false;
    BYTE* package = ModePackage(*reinterpret_cast<const char**>(screen + 0x0C));
    if (!package) return;
    BYTE** buttons = *reinterpret_cast<BYTE***>(package + 0x84);
    const auto count = *reinterpret_cast<unsigned*>(package + 0x88);
    unsigned next = firstModeHash;
    BYTE* end = screen + 0x40;
    for (BYTE* node = *reinterpret_cast<BYTE**>(end); node != end;
         node = *reinterpret_cast<BYTE**>(node)) {
        BYTE* button = *reinterpret_cast<BYTE**>(node + 0x1C);
        if (!button) continue;
        const auto hash = *reinterpret_cast<unsigned*>(button + 0x10);
        if (hash >= next && hash < firstModeHash + 7) next = hash + 1;
    }
    for (unsigned i = 0; i < count; ++i) {
        BYTE* button = buttons[i];
        if (*reinterpret_cast<unsigned*>(button + 0x10) != next) continue;
        reinterpret_cast<void (__cdecl*)(void*)>(0x4F6970)(button);
        *reinterpret_cast<unsigned*>(button + 0x1C) &= ~0x04000000u;
        playerRow = button;
        rowOwner = screen;
        DrawPlayerCount();
        return;
    }
}

void __fastcall ModeEvent(BYTE* screen, void*, unsigned msg, BYTE* sender, void* a, void* b) {
    constexpr unsigned introFinished = 0x35F8620B, highlight = 0xABC08912;
    constexpr unsigned accept = 0x0C407210, left = 0x9120409E, right = 0xB5971BF1;
    constexpr unsigned tutorial = 0xC519BFC8, tick = 0xC98356BA, back = 0x911AB364;
    if (selectionEnabled && *reinterpret_cast<int*>(0x777B4C) == 4) {
        if (msg == introFinished) {
            EndSplitJoin();
            AddPlayerRow(screen);
        }
        if (playerRow && screen == rowOwner) {
            if (msg == highlight) playerRowFocused = sender == playerRow;
            if (playerRowFocused && msg == highlight) {
                heldDirection = PlayerDirection();
                screen[0x54] = 0;
                SetCaption(*reinterpret_cast<BYTE**>(screen + 0x58),
                           "Choose the number of local players.");
                return;
            }
            if (sender == playerRow && msg == accept) {
                selectedPlayers = 2 + (selectedPlayers - 2 + 1) % 3;
                DrawPlayerCount();
                return;
            }
            if (playerRowFocused && msg == tick) {
                const int direction = PlayerDirection();
                if (direction && direction != heldDirection) {
                    selectedPlayers = 2 + (selectedPlayers - 2 + (direction < 0 ? 2 : 1)) % 3;
                    DrawPlayerCount();
                }
                heldDirection = direction;
                return;
            }
            if (playerRowFocused && (msg == tutorial || msg == left || msg == right)) return;
            if (msg == back) {
                playerRow = nullptr;
                rowOwner = nullptr;
            }
        }
    }
    stockModeEvent(screen, msg, sender, a, b);
}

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
        mov dword ptr [selectedPlayers], 2
        mov dword ptr [playerRow], 0
        mov dword ptr ds:[00777B4Ch], 4
        jmp dword ptr [openRaceModes]
    stock:
        cmp eax, 0A936C3A2h
        jmp dword ptr [continueAccept]
    }
}
}

unsigned SelectedSplitPlayers() { return selectedPlayers; }
void EnableSplitPlayerSelection() { selectionEnabled = true; }

bool InstallSplitMenu(PadLog log) {
    auto site = reinterpret_cast<BYTE*>(0x4B33DB);
    auto idle = reinterpret_cast<BYTE*>(0x4B3325);
    const BYTE expected[] = {0x3D, 0xA2, 0xC3, 0x36, 0xA9};
    const BYTE expectedIdle[] = {0xE8, 0x06, 0x39, 0x04, 0x00};
    auto modeHandler = reinterpret_cast<uintptr_t*>(0x6C5ED4);
    if (*modeHandler != reinterpret_cast<uintptr_t>(stockModeEvent)) {
        log("Split-Screen menu: incompatible race mode dispatcher");
        return false;
    }
    if (memcmp(site, expected, sizeof(expected)) || memcmp(idle, expectedIdle, sizeof(expectedIdle))) {
        log("Split-Screen menu: incompatible main menu handlers");
        return false;
    }
    DWORD old;
    const size_t length = 0x4B33E0 - 0x4B3325;
    if (!VirtualProtect(idle, length, PAGE_EXECUTE_READWRITE, &old)) return false;
    DWORD oldHandler, ignored;
    if (!VirtualProtect(modeHandler, sizeof(*modeHandler), PAGE_READWRITE, &oldHandler)) {
        VirtualProtect(idle, length, old, &ignored);
        return false;
    }
    *modeHandler = reinterpret_cast<uintptr_t>(&ModeEvent);
    VirtualProtect(modeHandler, sizeof(*modeHandler), oldHandler, &ignored);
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
