#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <cstdio>
#include <cstdarg>
#include <initializer_list>
#include "XInputDevices.h"

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

struct Devices { GUID id[2]; int count = 0; };
BOOL CALLBACK Collect(const DIDEVICEINSTANCEA* d, void* ctx) {
    auto& list = *static_cast<Devices*>(ctx);
    if (list.count < 2) list.id[list.count++] = d->guidInstance;
    return DIENUM_CONTINUE;
}
void Log(const char* fmt, ...) {
    va_list args; va_start(args, fmt); std::vprintf(fmt, args); va_end(args); std::puts("");
}

bool TestSonyReports();

// Exercise the actual dd0d6c9 callback against two adjacent game states.
bool TestWsfCamera(HMODULE module) {
    auto base = reinterpret_cast<BYTE*>(module);
    DIJOYSTATE2 states[2]{};
    *reinterpret_cast<void**>(base+0x170BCC) = states;
    *reinterpret_cast<float*>(base+0x170B84) = 10.0f;
    *reinterpret_cast<float*>(base+0x170B8C) = 10.0f;
    const auto poll = reinterpret_cast<void (__cdecl*)(void*)>(base+0x2D9D0);
    DWORD context[48]{};
    states[0].lRx = 5000;
    states[0].lRy = 0;
    states[1].lRx = -6000;
    states[1].lRy = 500;
    poll(context);
    context[0x9C/4] = sizeof(states[0]);
    poll(context);
    return states[1].lRx == -6000 && states[1].lRy == 0 &&
           *reinterpret_cast<LONG*>(base+0x170868) == 5000 &&
           *reinterpret_cast<LONG*>(base+0x17086C) == 0;
}

int wmain(int argc, wchar_t** argv) {
    // Optional local fixture: map the installed Widescreen Fix PE for identification
    // without running its entry point or installing game hooks in the test process.
    bool cameraCompat = argc == 2;
    HMODULE wsf = cameraCompat ? LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES) : nullptr;
    CHECK(!cameraCompat || wsf);
    CHECK(TestSonyReports());
    auto create = &DirectInput8Create;
    CHECK(InstallXInputDevices(reinterpret_cast<uintptr_t>(&create), false, Log));
    IDirectInput8A* di = nullptr;
    CHECK(SUCCEEDED(create(GetModuleHandleW(nullptr), 0x800, IID_IDirectInput8A, reinterpret_cast<void**>(&di), nullptr)));
    Devices list;
    CHECK(SUCCEEDED(di->EnumDevices(DI8DEVCLASS_GAMECTRL, Collect, &list, DIEDFL_ATTACHEDONLY)));
    CHECK(list.count == 2 && list.id[0] != list.id[1]);
    if (wsf) CHECK(TestWsfCamera(wsf));
    for (const auto& id : list.id) CHECK(di->GetDeviceStatus(id) == DI_OK);
    IDirectInputDevice8A* keyboard = nullptr;
    CHECK(SUCCEEDED(di->CreateDevice(GUID_SysKeyboard, &keyboard, nullptr)));
    keyboard->Release();

    IDirectInputDevice8A* pad[2] = {};
    for (int i = 0; i < list.count; ++i) {
        CHECK(SUCCEEDED(di->CreateDevice(list.id[i], &pad[i], nullptr)));
        CHECK(SUCCEEDED(pad[i]->SetDataFormat(&c_dfDIJoystick2)));
        DIPROPRANGE range = {{sizeof(DIPROPRANGE), sizeof(DIPROPHEADER), 0, DIPH_DEVICE}, -10000, 10000};
        CHECK(SUCCEEDED(pad[i]->SetProperty(DIPROP_RANGE, &range.diph)));
        CHECK(SUCCEEDED(pad[i]->Acquire()));
    }
    XPadSetVirtual(0, true, 0x1001, 127, 255, -32768, 32000, 12345, 0);
    XPadSetVirtual(1, true, 0x2000, 0, 0, 32000, 0, 0, 0);
    DIJOYSTATE2 p1{}, p2{};
    CHECK(SUCCEEDED(pad[0]->GetDeviceState(sizeof p1, &p1)));
    CHECK(SUCCEEDED(pad[1]->GetDeviceState(sizeof p2, &p2)));
    CHECK(p2.rgbButtons[1] && !p2.rgbButtons[0] && p2.lX > 9000);
    CHECK(p1.lX == -10000 && p1.lY < -9000 && p1.lRx > 3700);
    CHECK(p1.rgbButtons[0] && !p1.rgbButtons[1] && p1.rgdwPOV[0] == 0);
    CHECK(p1.rgbButtons[10] && p1.rgbButtons[11] && !p2.rgbButtons[10] && !p2.rgbButtons[11]);
    CHECK(p1.lRy == 0);
    CHECK(p1.lZ < -4900 && p1.rglSlider[0] == 10000 && p1.rglSlider[1] == -40);
    XINPUT_STATE splitP1{}, splitP2{};
    CHECK(ReadSplitPad(0, &splitP1));
    CHECK(ReadSplitPad(1, &splitP2));
    CHECK(splitP1.Gamepad.sThumbLX == -32768 && splitP2.Gamepad.sThumbLX == 32000);
    CHECK(splitP1.Gamepad.bRightTrigger == 255 && splitP2.Gamepad.bRightTrigger == 0);
    CHECK(splitP1.Gamepad.wButtons == 0x1001 && splitP2.Gamepad.wButtons == 0x2000);
    CHECK(!ReadSplitPad(-1, &splitP1) && !ReadSplitPad(4, &splitP2));
    CHECK(!ReadSplitPad(0, nullptr));
    XPadSetVirtual(2, true, 0x4000, 64, 0, 1024, 0, 0, 0);
    XPadSetVirtual(3, true, 0x8000, 0, 82, -1024, 0, 0, 0);
    Sleep(260);
    XINPUT_STATE p3{}, p4{};
    CHECK(ReadSplitPad(2, &p3) && ReadSplitPad(3, &p4));
    CHECK(p3.Gamepad.wButtons == 0x4000 && p3.Gamepad.bLeftTrigger == 64);
    CHECK(p4.Gamepad.wButtons == 0x8000 && p4.Gamepad.bRightTrigger == 82);
    CHECK(ReadSplitPad(0, &splitP1) && splitP1.Gamepad.wButtons == 0x1001);
    CHECK(ReadSplitPad(1, &splitP2) && splitP2.Gamepad.wButtons == 0x2000);
    // The fifth pad has an independent configuration position and can be
    // captured by the native second joystick without changing either race pad.
    XPadSetVirtual(4, true, XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0);
    Sleep(260);
    CHECK(ReadPhysicalSplitPad(4, &p4) && p4.Gamepad.wButtons == XINPUT_GAMEPAD_A);
    XPadSetVirtual(4, true, 0, 0, 0, 0, 0, 0, 0);
    char fifthName[64]{};
    CHECK(GetSplitPadName(4, fifthName, sizeof fifthName));
    SetSplitBindingCapture(4);
    DIDEVICEOBJECTDATA captured[32]{};
    DWORD count = 32;
    CHECK(SUCCEEDED(pad[1]->GetDeviceData(sizeof(*captured), captured, &count, 0)));
    CHECK(count == 0);
    XPadSetVirtual(4, true, XINPUT_GAMEPAD_X, 0, 255, 32767, 0, 0, 0);
    CHECK(SUCCEEDED(pad[1]->GetDeviceState(sizeof p2, &p2)));
    CHECK(p2.rgbButtons[2] && !p2.rgbButtons[1] && p2.lX > 9000 && p2.lZ == -10000);
    CHECK(ReadPhysicalSplitPad(4, &p4) && p4.Gamepad.wButtons == XINPUT_GAMEPAD_X);
    CHECK(SoloSplitPadSlot() == 4);
    CHECK(ReadSplitPad(1, &splitP2) && splitP2.Gamepad.wButtons == 0x2000);
    count = 32;
    CHECK(SUCCEEDED(pad[1]->GetDeviceData(sizeof(*captured), captured, &count, 0)));
    bool capturedFifthButton = false;
    for (DWORD i = 0; i < count; ++i)
        if (captured[i].dwOfs == DIJOFS_BUTTON2 && captured[i].dwData) capturedFifthButton = true;
    CHECK(capturedFifthButton);
    SetSplitBindingCapture(-1);
    CHECK(SUCCEEDED(pad[1]->GetDeviceState(sizeof p2, &p2)));
    CHECK(p2.rgbButtons[1] && !p2.rgbButtons[2]);
    XPadSetVirtual(4, false, 0, 0, 0, 0, 0, 0, 0);
    XPadSetVirtual(2, false, 0, 0, 0, 0, 0, 0, 0);
    XPadSetVirtual(3, false, 0, 0, 0, 0, 0, 0, 0);
    CHECK(!ReadSplitPad(2, &p3) && !ReadSplitPad(3, &p4));
    DIDEVICEOBJECTDATA events[32];
    DWORD n = 32;
    CHECK(SUCCEEDED(pad[0]->GetDeviceData(sizeof(*events), events, &n, 0)));
    // Move the camera up/down and return it to centre while using the pedals.
    for (int ry : {32767, -32768, 0}) {
        XPadSetVirtual(0, true, 0x1001, 255, 255, 0, 0, 0, static_cast<int16_t>(ry));
        CHECK(SUCCEEDED(pad[0]->GetDeviceState(sizeof p1, &p1)));
        CHECK(p1.lRx == 0 && p1.lRy == (ry > 0 ? -10000 : ry < 0 ? 9999 : 0));
    }
    XPadSetVirtual(1, false, 0, 0, 0, 0, 0, 0, 0);
    XPadSetVirtual(0, false, 0, 0, 0, 0, 0, 0, 0);
    CHECK(!ReadSplitPad(1, &splitP2) && !splitP2.Gamepad.wButtons && !splitP2.Gamepad.sThumbLX);
    CHECK(SUCCEEDED(pad[0]->GetDeviceState(sizeof p1, &p1)));
    CHECK(!p1.rgbButtons[0] && p1.rgdwPOV[0] == 0xFFFFFFFF && p1.lX == 0 && p1.lZ == 0);
    n = 32;
    CHECK(SUCCEEDED(pad[0]->GetDeviceData(sizeof(*events), events, &n, 0)));
    bool released = false;
    for (DWORD i = 0; i < n; ++i) if (events[i].dwOfs == DIJOFS_BUTTON0 && !events[i].dwData) released = true;
    CHECK(released);
    XPadSetVirtual(2, true, 0x10, 255, 0, 0, 0, 0, 0);
    Sleep(260);
    CHECK(SUCCEEDED(pad[0]->GetDeviceState(sizeof p1, &p1)));
    CHECK(p1.rgbButtons[7] && p1.lZ != 0);
    CHECK(ReadPhysicalSplitPad(0, &p3) && p3.Gamepad.wButtons == XINPUT_GAMEPAD_START);
    CHECK(SoloSplitPadSlot() == 0);
    for (int i = 0; i < list.count; ++i) pad[i]->Release();
    di->Release();
    return 0;
}
