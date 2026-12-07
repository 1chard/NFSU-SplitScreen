#include "SplitGarage.h"
#include "FrontendVisibility.h"
#include "FourPlayerGarage.h"
#include "SplitMenu.h"
#include "StockCarEntry.h"
#include "StockCarPaint.h"
#include <algorithm>
#include <cstring>
#include <initializer_list>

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
int joinedSeats;
bool primeJoinPanel;
const char* joinPrompt[] = {
    "Player 1 Please Press Start", "Player 2 Please Press Start",
    "Player 3 Please Press Start", "Player 4 Please Press Start"
};
bool savedPlayerCount;
int previousPlayerCount;
int& frontendPlayers = *reinterpret_cast<int*>(0x748F70);
bool fourEnabled, directCircuit, secondPair, rosterReady;
struct Choice {
    alignas(16) BYTE ride[0x720];
    DWORD key;
    int transmission;
};
Choice choices[4]{};
// RideInfo's 120 installed parts begin at +0x44C. BASE_PAINT is slot 30.
constexpr int bodyPaintOffset = 0x44C + 30 * sizeof(DWORD);
struct PaintSelection {
    const BYTE* row{};
    const void* playerThreePaint{};
    void* paint{};
};
PaintSelection paintSelection[2]{};

void* BodyPaint(const BYTE* ride) {
    return *reinterpret_cast<void* const*>(ride + bodyPaintOffset);
}

void InstallBodyPaint(BYTE* ride, void* paint) {
    // The native installer also increments the slot's revision and updates
    // dependent-part flags, as it does when editing paint in the garage.
    __asm {
        mov eax, ride
        mov ecx, 30
        mov edx, paint
        mov esi, 0057EA50h
        call esi
    }
}

// Each selector owns its list for the lifetime of this garage visit.
void* ExtraStockPaint(const BYTE* row, int port, const void* playerThreePaint) {
    if (!row) return nullptr;
    auto& selection = paintSelection[port];
    if (selection.row != row || selection.playerThreePaint != playerThreePaint) {
        selection = {row, playerThreePaint, nullptr};
        if (IsStockCarEntry(row))
            selection.paint = ContrastingStockPaint(BodyPaint(row + 0x10), BodyPaint(choices[0].ride),
                                                    BodyPaint(choices[1].ride), playerThreePaint);
    }
    return selection.paint;
}

int GaragePorts() {
    return secondPair ? static_cast<int>(SelectedSplitPlayers()) - 2 : 2;
}

const char* extraNames[] = {"Player 3", "Player 4"};

__declspec(naked) void RefreshGarageName() {
    __asm {
        cmp secondPair, 0
        je useNativeName
        mov edx, [ebx+68h]
        cmp edx, 1
        ja useNativeName
        mov edx, [extraNames+edx*4]
        mov [esp+8], edx
    useNativeName:
        push 004F68A0h
        ret
    }
}

DWORD& CarKey(int port) {
    return *reinterpret_cast<DWORD*>(0x758C28 + port * 0xF944);
}

int& Gearbox(int port) {
    return reinterpret_cast<int*>(0x758954)[port];
}

void UpdateExtraPreviews(const BYTE* selector);

void RestoreFirstPair() {
    if (!secondPair) return;
    UpdateExtraPreviews(nullptr);
    for (int port = 0; port < 2; ++port) {
        CarKey(port) = choices[port].key;
        Gearbox(port) = choices[port].transmission;
    }
    secondPair = false;
}

void GarageLabel(const char* package, DWORD label, const char* caption) {
    // FEPrintf takes the package in EAX and the object-name hash in EDI.
    const char* format = "%s";
    __asm {
        mov eax, package
        mov edi, label
        push caption
        push format
        mov ecx, 004F6850h
        call ecx
        add esp, 8
    }
}

void UpdateJoinPrompt(void* screen) {
    const char* package = *reinterpret_cast<const char**>(static_cast<BYTE*>(screen) + 0x0C);
    constexpr DWORD group = 0x7AF8FE3F; // PromptForJoyPort
    constexpr DWORD captions[] = {0xBE83E39D, 0xAAC5B87E}; // Player_1_Prompt, Player_2_Prompt
    constexpr DWORD upperBackground = 0x4CD8163B; // JoyPrompt_BG_p1
    const int port = joinedSeats - (secondPair ? 2 : 0);
    const bool waiting = port >= 0 && port < GaragePorts();
    SetFrontendObjectVisible(package, group, waiting);
    if (!waiting) return;
    // Both halves wait for the first controller in each pair. Once it joins,
    // uncover its garage while the second controller is assigned.
    SetFrontendObjectVisible(package, captions[1 - port], false);
    if (port == 1) SetFrontendObjectVisible(package, upperBackground, false);
    GarageLabel(package, captions[port], joinPrompt[joinedSeats]);
}

void PairLabels(void* screen) {
    const char* selector = *reinterpret_cast<const char**>(static_cast<BYTE*>(screen) + 0x0C);
    GarageLabel("GarageMain_2P.fng", 0x83003E0D, secondPair ? "Player 3" : "Player 1");
    GarageLabel("GarageMain_2P.fng", 0x83003E0E, secondPair ? extraNames[1] : "Player 2");
    GarageLabel(selector, 0xFF889714, secondPair ? "Player 3 Ready..." : "Player 1 Ready...");
    const char* bottomReady = "Player 2 Ready...";
    if (secondPair) bottomReady = GaragePorts() == 2 ? "Player 4 Ready..." : "";
    GarageLabel(selector, 0x4C82D3D5, bottomReady);
}

bool __cdecl ConfirmPair(BYTE* screen) {
    if (!FourPlayersRequested()) {
        EnableSplitTrackInput();
        return true;
    }
    using CopyRide = void* (WINAPI*)(void*, const void*);
    using NameHash = DWORD (__cdecl*)(const char*, ...);
    const auto copy = reinterpret_cast<CopyRide>(0x4323F0);
    const auto hash = reinterpret_cast<NameHash>(0x4F42F0);
    const void* playerThreePaint = nullptr;
    for (int port = 0; port < GaragePorts(); ++port) {
        const int seat = (secondPair ? 2 : 0) + port;
        Choice& choice = choices[seat];
        // The two selector objects start at +0x40 and +0x64. Their
        // selected list node (+0x0C) owns the complete RideInfo at +0x10.
        const BYTE* row = *reinterpret_cast<BYTE**>(screen + 0x4C + port * 0x24);
        if (!row) return false;
        copy(choice.ride, row + 0x10);
        if (secondPair) {
            if (void* paint = ExtraStockPaint(row, port, playerThreePaint)) InstallBodyPaint(choice.ride, paint);
            playerThreePaint = BodyPaint(choice.ride);
        }
        *reinterpret_cast<DWORD*>(choice.ride + 0x444) = hash("DUMMY_SKIN%d", seat + 1);
        *reinterpret_cast<DWORD*>(choice.ride + 0x448) = hash("DUMMY_WHEEL%d", seat + 1);
        choice.key = CarKey(port);
        choice.transmission = Gearbox(port);
        garageLog("Four-player garage: P%d car %08lX, model %d, transmission %d",
                  seat + 1, choice.key, *reinterpret_cast<int*>(choice.ride), choice.transmission);
    }
    if (secondPair) {
        RestoreFirstPair();
        rosterReady = true;
        EnableSplitTrackInput();
        return true;
    }
    // 0x4E141A tests the two car-ready and two transmission-ready flags.
    // Reuse the two live selectors, keeping their list nodes and previews.
    screen[0x58] = screen[0x90] = 0;
    // With only P3 left, keep the unused selector confirmed for the native ready check.
    if (SelectedSplitPlayers() == 4) screen[0x7C] = screen[0xAC] = 0;
    for (const char* name : {"P1_Ready", "P2_Ready"}) {
        __asm {
            mov edi, screen
            mov edi, [edi+0Ch]
            mov edx, name
            mov eax, 00414A10h
            call eax
        }
    }
    extraNames[1] = SelectedSplitPlayers() == 4 ? "Player 4" : "";
    secondPair = true;
    paintSelection[0] = paintSelection[1] = {};
    primeJoinPanel = true;
    primeButtons = true;
    pending[0] = pending[1] = 0;
    PairLabels(screen);
    return false;
}

__declspec(naked) void TrackSelection() {
    __asm {
        pushad
        push ebp
        call ConfirmPair
        add esp, 4
        test al, al
        popad
        jz waitForPair
        mov eax, 004F6360h
        jmp eax
    waitForPair:
        ret
    }
}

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

void UpdateExtraPreviews(const BYTE* selector) {
    BYTE* garage = FindScreen("GarageMain_2P.fng");
    if (!garage) return;
    const void* playerThreePaint = nullptr;
    for (int port = 0; port < GaragePorts(); ++port) {
        const BYTE* row = selector ? *reinterpret_cast<const BYTE* const*>(selector + 0x4C + port * 0x24) : nullptr;
        void* paint;
        if (selector) {
            if (!row) continue;
            paint = ExtraStockPaint(row, port, playerThreePaint);
            playerThreePaint = paint ? paint : BodyPaint(row + 0x10);
            if (!paint) continue;
        } else {
            if (!paintSelection[port].paint) continue;
            // The native preview copies keep their original paints.
            paint = BodyPaint(reinterpret_cast<const BYTE*>(port ? 0x748120 : 0x748850));
        }
        BYTE* child = reinterpret_cast<BYTE**>(garage + 0x40)[port];
        BYTE* loader = child ? *reinterpret_cast<BYTE**>(child + 0x114) : nullptr;
        if (!loader) continue;
        BYTE* ride = loader + 0x10;
        if (row && *reinterpret_cast<const int*>(row + 0x10) != *reinterpret_cast<int*>(ride)) continue;
        if (BodyPaint(ride) == paint) continue;
        alignas(16) BYTE painted[0x720];
        std::memcpy(painted, ride, sizeof painted);
        InstallBodyPaint(painted, paint);
        __asm {
            mov esi, loader
            lea eax, painted
            mov ecx, 004AF0E0h
            call ecx
        }
    }
}

void* __cdecl CreateGarage(void* package) {
    RestoreFirstPair();
    rosterReady = false;
    if (LocalMode()) {
        if (!savedPlayerCount) {
            previousPlayerCount = frontendPlayers;
            savedPlayerCount = true;
        }
        frontendPlayers = 2;
        pending[0] = pending[1] = 0;
        primeButtons = true;
        nextSeat = 0;
        joinedSeats = 0;
        primeJoinPanel = true;
        BeginSplitJoin();
        garageLog("Opening native two-player car select");
    }
    auto screen = originalCreate(package);
    if (screen && FourPlayersRequested()) PairLabels(screen);
    return screen;
}

void* __cdecl CreateMainMenu(void* package) {
    EndSplitJoin();
    RestoreFirstPair();
    rosterReady = false;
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

enum MenuSound { menuLeft = 1, menuRight = 2, menuAccept = 5, menuBack = 6, menuStart = 7 };

void PlayGarageSound(const void* screen, MenuSound sound) {
    const auto package = *reinterpret_cast<const char* const*>(static_cast<const BYTE*>(screen) + 0x0C);
    __asm {
        push package
        mov eax, sound
        mov edx, 004F8340h
        call edx
        add esp, 4
    }
}

void DispatchGarage(void* screen, DWORD message, void* object, DWORD mask, DWORD package) {
    if (secondPair && message == back && (mask == 1 || mask == 2)) {
        const int port = mask - 1;
        const BYTE* state = static_cast<const BYTE*>(screen);
        const BYTE* gearbox = state + 0x88 + port * 0x1C;
        // The native Back handler dismisses a gearbox first. Once the
        // chooser closes, return ownership of both profiles to P1/P2.
        if (!gearbox[8] && !gearbox[9]) RestoreFirstPair();
    }
    originalNotify(screen, message, object, mask, package);
}

void PollGarage(void* screen, DWORD package) {
    XINPUT_STATE states[2]{};
    const int first = secondPair ? 2 : 0;
    const int ports = (std::min)(joinedSeats - first, GaragePorts());
    if (ports <= 0) return;
    for (int port = 0; port < ports; ++port)
        ReadSplitPad(first + port, &states[port]);
    const int keyboardSeat = SplitKeyboardSeat() - static_cast<int>(first);
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    const bool focused = foregroundPid == GetCurrentProcessId();
    for (int seat = 0; seat < ports; ++seat) {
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
        garageLog("Car select P%d command %08lX", first + seat + 1, message);
        const bool extraSeat = secondPair;
        if (extraSeat && message == accept) PlayGarageSound(screen, menuAccept);
        if (extraSeat && message == back) PlayGarageSound(screen, menuBack);
        if (extraSeat && message == start) PlayGarageSound(screen, menuStart);
        const auto gearbox = static_cast<const BYTE*>(screen) + 0x88 + seat * 0x1C;
        const int selected = *reinterpret_cast<const int*>(gearbox + 4);
        DispatchGarage(screen, message, nullptr, 1u << seat, package);
        // The car carousel plays its own sound. The transmission toggle
        // updates its choice silently when we call the notification directly.
        if (extraSeat && (message == left || message == right) &&
            selected != *reinterpret_cast<const int*>(gearbox + 4))
            PlayGarageSound(screen, message == left ? menuLeft : menuRight);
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
        if (secondPair) UpdateExtraPreviews(static_cast<const BYTE*>(screen));
        const int first = secondPair ? 2 : 0;
        if (joinedSeats < first + GaragePorts()) {
            if (primeJoinPanel) UpdateJoinPrompt(screen);
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            const int claim = PollSplitJoin(joinedSeats, !primeJoinPanel && pid == GetCurrentProcessId());
            primeJoinPanel = false;
            if (claim < 0) {
                if (secondPair) PlayGarageSound(screen, menuBack);
                DispatchGarage(screen, back, nullptr, 1, package);
                return;
            } else if (claim > 0) {
                ++joinedSeats;
                if (secondPair) PlayGarageSound(screen, menuStart);
                UpdateJoinPrompt(screen);
                PairLabels(screen);
                primeButtons = true;
            }
        }
        PollGarage(screen, package);
        return;
    }
    if (message == left || message == right || message == accept || message == back || message == start) {
        // The stock scanner can merge both pads and the keyboard as port 1.
        // Keep mouse clicks on frontend hotspots, and route pad/key presses
        // exactly once through the assigned seat above.
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000) &&
            !(GetAsyncKeyState(VK_RBUTTON) & 0x8000)) return;
        if (message != back && joinedSeats <= (secondPair ? 2 : 0)) return;
        deviceMask = 1;
    }
    DispatchGarage(screen, message, object, deviceMask, package);
}
}

extern "C" bool FourPlayersRequested() {
    const unsigned mode = *reinterpret_cast<const unsigned*>(0x777CC8);
    return fourEnabled && SelectedSplitPlayers() > 2 && (directCircuit || (LocalMode() && (mode <= 1 || mode == 5 || mode == 6)));
}

extern "C" const void* FourPlayerRide(int seat) {
    return rosterReady && seat >= 0 && static_cast<unsigned>(seat) < SelectedSplitPlayers() ? choices[seat].ride : nullptr;
}

extern "C" int FourPlayerTransmission(int seat) {
    return rosterReady && seat >= 0 && static_cast<unsigned>(seat) < SelectedSplitPlayers() ? choices[seat].transmission : -1;
}

bool InstallFourPlayerGarage(PadLog log) {
    auto call = reinterpret_cast<BYTE*>(0x4E1455);
    auto nameCall = reinterpret_cast<BYTE*>(0x4B0A40);
    const BYTE expected[] = {0xE8,0x06,0x4F,0x01,0x00};
    const BYTE nameExpected[] = {0xE8,0x5B,0x5E,0x04,0x00};
    DWORD old, oldName, ignored;
    if (memcmp(call, expected, sizeof expected) || memcmp(nameCall, nameExpected, sizeof nameExpected) ||
        !VirtualProtect(call, sizeof expected, PAGE_EXECUTE_READWRITE, &old)) return false;
    if (!VirtualProtect(nameCall, sizeof nameExpected, PAGE_EXECUTE_READWRITE, &oldName)) {
        VirtualProtect(call, sizeof expected, old, &ignored);
        return false;
    }
    const DWORD nameOffset = reinterpret_cast<DWORD>(&RefreshGarageName) - reinterpret_cast<DWORD>(nameCall + 5);
    memcpy(nameCall + 1, &nameOffset, sizeof nameOffset);
    FlushInstructionCache(GetCurrentProcess(), nameCall, sizeof nameExpected);
    VirtualProtect(nameCall, sizeof nameExpected, oldName, &ignored);
    const DWORD offset = reinterpret_cast<DWORD>(&TrackSelection) - reinterpret_cast<DWORD>(call + 5);
    memcpy(call + 1, &offset, sizeof offset);
    FlushInstructionCache(GetCurrentProcess(), call, sizeof expected);
    VirtualProtect(call, sizeof expected, old, &ignored);
    wchar_t test[2]{};
    directCircuit = GetEnvironmentVariableW(L"NFSU_SPLIT_TEST", test, 2) == 1 && test[0] == L'1';
    fourEnabled = true;
    log("Four-player split-screen garage enabled");
    return true;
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
