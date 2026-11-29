#include "SplitGarage.h"

namespace {
using CreateScreen = void* (__cdecl*)(void*);
using Notify = void (__thiscall*)(void*, DWORD, void*, DWORD, DWORD);
const auto originalCreate = reinterpret_cast<CreateScreen>(0x4E0740);
const auto originalMainMenu = reinterpret_cast<CreateScreen>(0x4B2B70);
const auto originalNotify = reinterpret_cast<Notify>(0x4E1290);
constexpr DWORD frameTick = 0xC98356BA;
constexpr DWORD accept = 0x406415E3;
constexpr DWORD back = 0x911AB364;
constexpr DWORD left = 0x9120409E;
constexpr DWORD right = 0xB5971BF1;
constexpr DWORD start = 0xB5AF2461;
PadLog garageLog;
WORD previousButtons[2];
DWORD pending[2];
bool primeButtons;
int nextSeat;
bool savedPlayerCount;
int previousPlayerCount;
int& frontendPlayers = *reinterpret_cast<int*>(0x748F70);

// Each child of GarageMain_2P owns a main car and its mirrored counterpart.
// The FE renderer at 0x570950 checks model+0x730 against view+4. Reflection
// view 4 also admits *every* mirrored model, irrespective of its owner.
struct PreviewModel {
    BYTE* car{};
    int originalView{};
    int originalEnabled{};
};
PreviewModel previews[2][2];
bool previewsBound;

BYTE* FindScreen(const char* name) {
    uintptr_t record;
    __asm {
        push 00746104h
        mov eax, name
        mov edx, 004F3F90h
        call edx
        mov record, eax
    }
    if (!record || !*reinterpret_cast<void**>(record + 0x18)) return nullptr;
    return *reinterpret_cast<BYTE**>(record + 0x14);
}

bool LocalMode() {
    return *reinterpret_cast<const int*>(0x777B4C) == 4;
}

void* __cdecl CreateGarage(void* package) {
    if (LocalMode()) {
        if (!savedPlayerCount) {
            previousPlayerCount = frontendPlayers;
            savedPlayerCount = true;
        }
        frontendPlayers = 2;
        pending[0] = pending[1] = 0;
        primeButtons = true;
        nextSeat = 0;
        garageLog("Opening native two-player car select");
    }
    return originalCreate(package);
}

void* __cdecl CreateMainMenu(void* package) {
    // Track select, race setup and an entire race can separate garage visits.
    // Keep both players until the session actually returns to MU_Main_PC.
    if (savedPlayerCount) {
        frontendPlayers = previousPlayerCount;
        savedPlayerCount = false;
    }
    return originalMainMenu(package);
}

WORD KeyboardButtons() {
    WORD result = 0;
    if (GetAsyncKeyState(VK_LEFT) & 0x8000) result |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (GetAsyncKeyState(VK_RIGHT) & 0x8000) result |= XINPUT_GAMEPAD_DPAD_RIGHT;
    if (GetAsyncKeyState(VK_RETURN) & 0x8000) result |= XINPUT_GAMEPAD_A;
    if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) result |= XINPUT_GAMEPAD_B;
    return result;
}

DWORD Command(WORD pressed) {
    if (pressed & XINPUT_GAMEPAD_B) return back;
    if (pressed & XINPUT_GAMEPAD_A) return accept;
    if (pressed & XINPUT_GAMEPAD_START) return start;
    if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) return left;
    if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) return right;
    return 0;
}

void PollGarage(void* screen, DWORD package) {
    XINPUT_STATE states[2]{};
    bool present[2] = {ReadSplitPad(0, &states[0]), ReadSplitPad(1, &states[1])};
    const int keyboardSeat = !present[0] ? 0 : !present[1] ? 1 : -1;
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    const bool focused = foregroundPid == GetCurrentProcessId();
    for (int seat = 0; seat < 2; ++seat) {
        const auto& pad = states[seat].Gamepad;
        WORD buttons = pad.wButtons;
        if (pad.sThumbLX < -16000) buttons |= XINPUT_GAMEPAD_DPAD_LEFT;
        if (pad.sThumbLX > 16000) buttons |= XINPUT_GAMEPAD_DPAD_RIGHT;
        if (seat == keyboardSeat) buttons |= KeyboardButtons();
        if (focused && !primeButtons && !pending[seat])
            pending[seat] = Command(buttons & ~previousButtons[seat]);
        if (!focused) pending[seat] = 0;
        previousButtons[seat] = buttons;
    }
    primeButtons = !focused;
    // Two players can confirm on the same frame. A command may close the
    // screen, so keep the other command for its next active-frame message.
    const int seat = pending[nextSeat] ? nextSeat : 1 - nextSeat;
    const DWORD message = pending[seat];
    if (message) {
        pending[seat] = 0;
        nextSeat = 1 - seat;
        garageLog("Car select P%d command %08lX", seat + 1, message);
        originalNotify(screen, message, nullptr, 1u << seat, package);
    }
}

void __fastcall GarageNotification(void* screen, void*, DWORD message, void* object,
                                   DWORD deviceMask, DWORD package) {
    if (!LocalMode()) {
        originalNotify(screen, message, object, deviceMask, package);
        return;
    }
    if (message == frameTick) {
        originalNotify(screen, message, object, deviceMask, package);
        PollGarage(screen, package);
        return;
    }
    if (message == left || message == right || message == accept || message == back || message == start) {
        // The stock scanner can merge both pads and the keyboard as port 1.
        // Keep mouse clicks on frontend hotspots, and route pad/key presses
        // exactly once through the assigned seat above.
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000) &&
            !(GetAsyncKeyState(VK_RBUTTON) & 0x8000)) return;
        deviceMask = 1;
    }
    originalNotify(screen, message, object, deviceMask, package);
}
}

bool SplitGarageHasPreviews() {
    if (*reinterpret_cast<const int*>(0x77A920) != 3 || !LocalMode() ||
        !FindScreen("MU_MultiplayerCarSelect.fng")) return false;
    BYTE* garage = FindScreen("GarageMain_2P.fng");
    if (!garage || *reinterpret_cast<uintptr_t*>(garage) != 0x6C61F0) return false;
    for (int seat = 0; seat < 2; ++seat) {
        auto child = reinterpret_cast<BYTE**>(garage + 0x40)[seat];
        if (!child) return false;
        for (int copy = 0; copy < 2; ++copy) {
            auto car = reinterpret_cast<BYTE**>(child + 0x40)[copy];
            if (!car || *reinterpret_cast<int*>(car + 0x730) != seat + 1) return false;
            previews[seat][copy] = {car, seat + 1, *reinterpret_cast<int*>(car + 0x994)};
        }
    }
    previewsBound = true;
    return true;
}

void SplitGarageRenderSeat(int seat) {
    if (!previewsBound) return;
    for (int owner = 0; owner < 2; ++owner) {
        for (const auto& model : previews[owner]) {
            // Both draws use the main FE camera (view 1). Leave streaming,
            // transforms, wheel/skin textures and the owned RideInfos intact.
            *reinterpret_cast<int*>(model.car + 0x730) = owner == seat ? 1 : model.originalView;
            *reinterpret_cast<int*>(model.car + 0x994) =
                (seat < 0 || owner == seat) ? model.originalEnabled : 0;
        }
    }
    if (seat < 0) previewsBound = false;
}

bool InstallSplitGarage(PadLog log) {
    auto factory = reinterpret_cast<CreateScreen*>(0x6F993C);
    auto mainMenu = reinterpret_cast<CreateScreen*>(0x6F9E50);
    auto notification = reinterpret_cast<void**>(0x6C36BC);
    if (!log || *factory != originalCreate || *mainMenu != originalMainMenu ||
        *notification != reinterpret_cast<void*>(originalNotify))
        return false;
    DWORD oldProtection;
    if (!VirtualProtect(notification, sizeof(*notification), PAGE_READWRITE, &oldProtection))
        return false;
    garageLog = log;
    *notification = reinterpret_cast<void*>(&GarageNotification);
    DWORD ignored;
    VirtualProtect(notification, sizeof(*notification), oldProtection, &ignored);
    // The game's package registry is in the writable .data section.
    *factory = &CreateGarage;
    *mainMenu = &CreateMainMenu;
    return true;
}
