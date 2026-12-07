// The PC game opens two DirectInput joysticks. Keep those interfaces alive
// while controller configuration, single-player driving, and split-screen
// sessions route the appropriate physical pad into each poll.

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <iterator>
#include <new>
#include <initializer_list>
#include <cstring>
#ifdef NFSU_SPLIT_QA
#include <cstdio>
#endif

#include "XInputDevices.h"
#include "WsfCamera.h"
#include "DualSense.h"
#include "XboxWgi.h"

bool ReadWgiDisplayName(int pad, char* name, size_t capacity);
const char* SonyDisplayName(int index);
void SetSonyMotors(int index, BYTE low, BYTE high);
void StartSonyPads(DsLogFn log);
void SetSonyPlayerLights(int index, int seat);

namespace {

// ---------------------------------------------------------------- XInput (loaded dynamically)
struct XPadState {
    DWORD packet;
    WORD buttons;
    BYTE leftTrigger, rightTrigger;
    SHORT thumbLX, thumbLY, thumbRX, thumbRY;
};
typedef DWORD(WINAPI* XInputGetStateFn)(DWORD, XPadState*);
XInputGetStateFn g_xinputGetState;
using SetXInputMotors = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);
SetXInputMotors g_xinputSetState;

PadLog g_log;
bool g_nativeSony;

enum : WORD {
    XB_DPAD_UP = 0x0001, XB_DPAD_DOWN = 0x0002, XB_DPAD_LEFT = 0x0004, XB_DPAD_RIGHT = 0x0008,
    XB_START = 0x0010, XB_BACK = 0x0020, XB_LTHUMB = 0x0040, XB_RTHUMB = 0x0080,
    XB_LB = 0x0100, XB_RB = 0x0200, XB_A = 0x1000, XB_B = 0x2000, XB_X = 0x4000, XB_Y = 0x8000,
};

constexpr int kRealPads = 4;            // Xbox pads 0..3, the XInput user indices
constexpr int kDebugPads = 6;           // test pads 4..9 driven by XPadSetVirtual
constexpr int kDsFirst = kRealPads + kDebugPads;   // native DualSense pads 10..17
constexpr int kDsEnd = kDsFirst + kDsMax;
constexpr int kXboxExtra = 4;           // Xbox pads 5..8 are pads 18..21, WGI only
constexpr int kMaxPads = kDsEnd + kXboxExtra;
constexpr int kVirtualDevices = 2;     // the game has two joystick slots
constexpr int kRaceSeats = 4;          // P3/P4 are read directly by the race mapper
bool IsDs(int pad) { return pad >= kDsFirst && pad < kDsEnd; }

// Number of an Xbox pad in XboxWgi.cpp, -1 = not an Xbox pad.
int WgiIndex(int pad) {
    if (pad >= 0 && pad < kRealPads) return pad;
    return pad >= kDsEnd && pad < kMaxPads ? pad - kDsEnd + kRealPads : -1;
}

bool g_virtualConnected[kDebugPads];
XPadState g_virtual[kDebugPads];

DWORD GetPad(int pad, XPadState* s) {

    if (IsDs(pad)) {
        static_assert(sizeof(DsPadState) == sizeof(XPadState), "DsPadState mirrors XPadState");
        return DsState(pad - kDsFirst, reinterpret_cast<DsPadState*>(s), nullptr) ? ERROR_SUCCESS
                                                                                 : ERROR_DEVICE_NOT_CONNECTED;
    }
    if (pad >= kRealPads && pad < kDsFirst) {
        if (!g_virtualConnected[pad - kRealPads]) return ERROR_DEVICE_NOT_CONNECTED;
        *s = g_virtual[pad - kRealPads];
        return ERROR_SUCCESS;
    }
    int wgi = WgiIndex(pad);
    if (wgi < 0) return ERROR_DEVICE_NOT_CONNECTED;
    if (WgiLive()) {                             // XboxWgi.h; without it a pad number is the XInput user index
        static_assert(sizeof(WgiPadState) == sizeof(XPadState), "WgiPadState mirrors XPadState");
        return WgiReadPad(wgi, reinterpret_cast<WgiPadState*>(s)) ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
    }
    return g_xinputGetState && pad < kRealPads ? g_xinputGetState(pad, s) : ERROR_DEVICE_NOT_CONNECTED;
}

constexpr int stickDeadZone = 12000, triggerDeadZone = 30;

bool PadActive(const XPadState& s) {
    return s.buttons || s.leftTrigger > triggerDeadZone || s.rightTrigger > triggerDeadZone ||
           abs(s.thumbLX) > stickDeadZone || abs(s.thumbLY) > stickDeadZone ||
           abs(s.thumbRX) > stickDeadZone || abs(s.thumbRY) > stickDeadZone;
}

// Instance GUID {58494E50-0000-0000-xxxx-000000000000} ("XINP") carries the XInput user index in Data4[0].
GUID PadInstanceGuid(int i) {
    GUID g = {0x58494E50, 0, 0, {static_cast<BYTE>(i), 0, 0, 0, 0, 0, 0, 0}};
    return g;
}

int PadIndexFromGuid(const GUID& g) {
    GUID base = PadInstanceGuid(0);
    if (g.Data1 != base.Data1 || g.Data2 || g.Data3 || g.Data4[0] >= kVirtualDevices) return -1;
    for (int b = 1; b < 8; ++b)
        if (g.Data4[b]) return -1;
    return g.Data4[0];
}

// The camera hook belongs to the Widescreen Fix and may load after this ASI.
// The game first enumerates controllers after all plugins are initialized.
int VisibleSlots() {
    return PrepareWsfCamera(g_log) ? kVirtualDevices : 1;
}

// Configuration positions belong to physical controllers. START assigns a
// race seat without changing the device's position or saved bindings.
int physicalPads[kSplitPadPositions] = {-1, -1, -1, -1, -1};
// A backend slot retains its last physical position across hotplug, provided
// another connected controller hasn't taken that position in the meantime.
unsigned positionRevision;
int seatPads[kRaceSeats] = {-1, -1, -1, -1};
int captureSlot = -1;
unsigned captureGeneration;
bool gameInput;

int lastSoloSlot = -1;

// Remember the last meaningful position so slow movement counts too. The
// smaller release threshold prevents drift near the dead zone from switching
// the rumble destination back and forth.
bool AxisMoved(int value, int& previous, int deadZone, int step) {
    if (abs(value) <= deadZone - step) previous = 0;
    if (abs(value) <= deadZone || (previous && abs(value - previous) < step)) return false;
    previous = value;
    return true;
}

struct PhysicalActivity {
    WORD buttons;
    int lt, rt, lx, ly, rx, ry;

    bool Update(const XPadState& pad) {
        bool used = (pad.buttons & ~buttons) != 0;
        buttons = pad.buttons;
        used |= AxisMoved(pad.leftTrigger, lt, triggerDeadZone, 8);
        used |= AxisMoved(pad.rightTrigger, rt, triggerDeadZone, 8);
        used |= AxisMoved(pad.thumbLX, lx, stickDeadZone, 3500);
        used |= AxisMoved(pad.thumbLY, ly, stickDeadZone, 3500);
        used |= AxisMoved(pad.thumbRX, rx, stickDeadZone, 3500);
        used |= AxisMoved(pad.thumbRY, ry, stickDeadZone, 3500);
        return used;
    }
};
PhysicalActivity activity[kSplitPadPositions]{};

struct MotorState {
    WORD low, high;
};
MotorState lastMotors[kMaxPads]{};

void WriteMotors(int pad, WORD low, WORD high) {
    const int xbox = WgiIndex(pad);
    auto& previous = lastMotors[pad];
    if (xbox >= 0 && WgiLive()) {
        if (g_xinputSetState && (previous.low || previous.high)) {
            XINPUT_VIBRATION stop{};
            g_xinputSetState(xbox, &stop);
            previous = {};
        }
        // The WGI worker times out the request if the race loop stops.
        WgiSetVibration(xbox, low / 65535.0f, high / 65535.0f, 0, 0);
        return;
    }
    if (previous.low == low && previous.high == high) return;
    if (IsDs(pad)) {
        SetSonyMotors(pad - kDsFirst, static_cast<BYTE>(low >> 8), static_cast<BYTE>(high >> 8));
    } else if (xbox >= 0 && g_xinputSetState && xbox < kRealPads) {
        XINPUT_VIBRATION motors{low, high};
        if (g_xinputSetState(xbox, &motors) != ERROR_SUCCESS) return;
    }
    previous = {low, high};
}
bool g_present[kMaxPads];
bool manualSeats, primeJoin, enterHeld, escapeHeld;
bool splitTrackInput, primeTrackInput;
WORD heldTrackButtons[kMaxPads]{};
int keyboardOwner = -1;
WORD joinButtons[kMaxPads]{};
DWORD g_lastScan;
bool g_scanned;
SRWLOCK g_routeLock = SRWLOCK_INIT;

#ifdef NFSU_SPLIT_QA
// Per-seat XInput masks plus full-scale trigger/stick bits. A valid file
// also represents connected idle pads, so a release is observable.
int ReadQaPads(XPadState (&states)[kMaxPads]) {
    HANDLE file = CreateFileW(L"split-qa-pads.txt", GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return -1;
    char bytes[80]{};
    DWORD length{};
    BOOL read = ReadFile(file, bytes, sizeof(bytes) - 1, &length, nullptr);
    CloseHandle(file);
    unsigned values[kSplitPadPositions]{};
    const int count = read ? sscanf_s(bytes, "%x %x %x %x %x", &values[0], &values[1],
                                      &values[2], &values[3], &values[4]) : 0;
    for (int i = 0; i < count; ++i) {
        const unsigned value = values[i];
        auto& pad = states[kRealPads + i];
        pad.packet = value;
        pad.buttons = static_cast<WORD>(value);
        pad.rightTrigger = (value & 0x10000) ? 255 : 0;
        pad.leftTrigger = (value & 0x20000) ? 255 : 0;
        if (value & 0x40000) pad.thumbLX = -32768;
        if (value & 0x80000) pad.thumbLX = 32767;
        if (value & 0x100000) pad.thumbLY = 32767;
        if (value & 0x200000) pad.thumbLY = -32768;
    }
    return count;
}

#endif

void RefreshOwners(XPadState (&states)[kMaxPads], bool configuring) {
    const DWORD now = GetTickCount();
    const bool scan = configuring || !g_scanned || now - g_lastScan >= 250;
    if (scan) { g_scanned = true; g_lastScan = now; }
#ifdef NFSU_SPLIT_QA
    const int simulated = ReadQaPads(states);
    if (simulated > 0) configuring = true;
#endif
    for (int pad = 0; pad < kMaxPads; ++pad) {
#ifdef NFSU_SPLIT_QA
        if (simulated >= 0) {
            g_present[pad] = pad >= kRealPads && pad < kRealPads + simulated;
            continue;
        }
#endif
        if (scan || g_present[pad])
            g_present[pad] = GetPad(pad, &states[pad]) == ERROR_SUCCESS;
    }
    int count = 0;
    for (int slot = 0; slot < kSplitPadPositions; ++slot) {
        const int pad = physicalPads[slot];
        if (pad < 0) continue;
        if (!g_present[pad]) {
            WriteMotors(pad, 0, 0);
            if (IsDs(pad)) SetSonyPlayerLights(pad - kDsFirst, -1);
            lastMotors[pad] = {};
            if (lastSoloSlot == slot) lastSoloSlot = -1;
            ++positionRevision;
            continue;
        }
        if (count != slot) {
            physicalPads[count] = pad;
            activity[count] = activity[slot];
            if (lastSoloSlot == slot) lastSoloSlot = count;
            if (!manualSeats && IsDs(pad)) SetSonyPlayerLights(pad - kDsFirst, count);
        }
        ++count;
    }
    for (int slot = count; slot < kSplitPadPositions; ++slot) {
        physicalPads[slot] = -1;
        activity[slot] = {};
    }
    for (int pad = 0; pad < kMaxPads; ++pad) {
        if (!g_present[pad] || (!gameInput && !configuring && !manualSeats && !PadActive(states[pad]))) continue;
        if (std::find(std::begin(physicalPads), std::end(physicalPads), pad) != std::end(physicalPads)) continue;
        if (count == kSplitPadPositions) break;
        const int slot = count++;
        physicalPads[slot] = pad;
        ++positionRevision;
        if (!manualSeats && IsDs(pad)) SetSonyPlayerLights(pad - kDsFirst, slot);
        g_log("Pad %d assigned to controller position %d", pad, slot + 1);
    }
    int activeSlot = -1;
    for (int slot = 0; slot < kSplitPadPositions; ++slot) {
        const int pad = physicalPads[slot];
        if (pad >= 0 && g_present[pad] && activity[slot].Update(states[pad]) &&
            (activeSlot < 0 || slot == lastSoloSlot)) activeSlot = slot;
    }
    if (activeSlot >= 0) lastSoloSlot = activeSlot;
}

int SeatPad(int seat) {
    return manualSeats ? seatPads[seat] : physicalPads[seat];
}

// The shared track and race-options screens use the native FE scanner.
// Forward menu buttons through its first device while keeping the selected
// controllers bound to their race seats.
void MergeTrackInput(XPadState& output, const XPadState (&states)[kMaxPads]) {
    for (int source : physicalPads) {
        if (source < 0 || source == seatPads[0] || source == seatPads[1]) continue;
        const auto& pad = states[source];
        WORD buttons = pad.buttons;
        if (pad.thumbLX < -stickDeadZone) buttons |= XB_DPAD_LEFT;
        if (pad.thumbLX > stickDeadZone) buttons |= XB_DPAD_RIGHT;
        if (pad.thumbLY < -stickDeadZone) buttons |= XB_DPAD_DOWN;
        if (pad.thumbLY > stickDeadZone) buttons |= XB_DPAD_UP;
        // In particular, wait for the garage's last confirmation to be released.
        auto& held = heldTrackButtons[source];
        held = primeTrackInput ? buttons : held & buttons;
        output.buttons |= buttons & ~held;
    }
    primeTrackInput = false;
}

int DefaultSoloSlot() {
    if (lastSoloSlot >= 0) {
        const int pad = physicalPads[lastSoloSlot];
        if (pad >= 0 && g_present[pad]) return lastSoloSlot;
    }
    for (int slot = 0; slot < kSplitPadPositions; ++slot)
        if (physicalPads[slot] >= 0 && g_present[physicalPads[slot]]) return slot;
    return -1;
}

bool ReadSlot(int slot, XPadState& result, bool physical = false) {
    XPadState states[kMaxPads]{};
    AcquireSRWLockExclusive(&g_routeLock);
    RefreshOwners(states, false);
    const int pad = physical ? physicalPads[slot] : SeatPad(slot);
    const bool connected = pad >= 0 && g_present[pad];
    result = connected ? states[pad] : XPadState{};
    ReleaseSRWLockExclusive(&g_routeLock);
    return connected;
}

void FillDeviceInstance(DIDEVICEINSTANCEA* d, int pad) {
    DWORD size = d->dwSize ? d->dwSize : sizeof(DIDEVICEINSTANCEA);
    memset(d, 0, size);
    d->dwSize = size;
    d->guidInstance = PadInstanceGuid(pad);
    // product GUID of a wired Xbox 360 pad as DirectInput reports it ("PIDVID" + VID 045E / PID 028E)
    d->guidProduct = {0x028E045E, 0x0000, 0x0000, {0x00, 0x00, 'P', 'I', 'D', 'V', 'I', 'D'}};
    d->dwDevType = DI8DEVTYPE_GAMEPAD | (DI8DEVTYPEGAMEPAD_STANDARD << 8) | DIDEVTYPE_HID;
    wsprintfA(d->tszInstanceName, "Split Screen Pad %d", pad + 1);
    lstrcpyA(d->tszProductName, "Controller (XBOX 360 For Windows)");
}

// ---------------------------------------------------------------- virtual device
LONG Scale(int v, int inMax, LONG outMin, LONG outMax) {
    // [-inMax, inMax] -> [outMin, outMax]
    double t = (static_cast<double>(v) + inMax) / (2.0 * inMax);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return static_cast<LONG>(outMin + t * (outMax - outMin));
}

// DirectInput object GUIDs (dinput.h declares them, dxguid.lib defines them; spelled out to avoid the lib)
const GUID kGuidXAxis  = {0xA36D02E0, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const GUID kGuidYAxis  = {0xA36D02E1, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const GUID kGuidZAxis  = {0xA36D02E2, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const GUID kGuidRxAxis = {0xA36D02F4, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const GUID kGuidRyAxis = {0xA36D02F5, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const GUID kGuidButton = {0xA36D02F0, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const GUID kGuidPov    = {0xA36D02F2, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};

// The objects of an Xbox pad as Windows exposes it to DirectInput (c_dfDIJoystick2 offsets).
struct PadObject {
    DWORD ofs, type;
    const GUID* guid;
    const char* name;
};
constexpr int kButtons = 12;
constexpr int kAxes = 7;
const DWORD axisOffsets[kAxes] = {DIJOFS_X, DIJOFS_Y, DIJOFS_Z, DIJOFS_RX, DIJOFS_RY, DIJOFS_SLIDER(0), DIJOFS_SLIDER(1)};
const PadObject kObjects[] = {
    {0x00, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(0), &kGuidXAxis, "Left Stick X"},
    {0x04, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(1), &kGuidYAxis, "Left Stick Y"},
    {0x08, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(2), &kGuidZAxis, "Triggers"},
    {0x0C, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(3), &kGuidRxAxis, "Right Stick X"},
    {0x10, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(4), &kGuidRyAxis, "Right Stick Y"},
    {DIJOFS_SLIDER(0), DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(5), &GUID_Slider, "Accelerator (RT/R2)"},
    {DIJOFS_SLIDER(1), DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(6), &GUID_Slider, "Brake (LT/L2)"},
    {0x20, DIDFT_POV | DIDFT_MAKEINSTANCE(0), &kGuidPov, "D-Pad"},
    {0x30, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(0), &kGuidButton, "A"},
    {0x31, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(1), &kGuidButton, "B"},
    {0x32, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(2), &kGuidButton, "X"},
    {0x33, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(3), &kGuidButton, "Y"},
    {0x34, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(4), &kGuidButton, "LB"},
    {0x35, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(5), &kGuidButton, "RB"},
    {0x36, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(6), &kGuidButton, "Back"},
    {0x37, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(7), &kGuidButton, "Start"},
    {0x38, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(8), &kGuidButton, "Left Stick"},
    {0x39, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(9), &kGuidButton, "Right Stick"},
    {0x3A, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(10), &kGuidButton, "LT/L2"},
    {0x3B, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(11), &kGuidButton, "RT/R2"},
};

void FillObject(DIDEVICEOBJECTINSTANCEA* o, const PadObject& src) {
    DWORD size = o->dwSize ? o->dwSize : sizeof(DIDEVICEOBJECTINSTANCEA);
    memset(o, 0, size);
    o->dwSize = size;
    o->guidType = *src.guid;
    o->dwOfs = src.ofs;
    o->dwType = src.type;
    lstrcpynA(o->tszName, src.name, MAX_PATH);
}

const PadObject* FindObject(DWORD obj, DWORD how) {
    for (const auto& o : kObjects) {
        if (how == DIPH_BYOFFSET && o.ofs == obj) return &o;
        if (how == DIPH_BYID && (o.type & 0x00FFFFFF) == (obj & 0x00FFFFFF)) return &o;
    }
    return nullptr;
}



class XInputDevice final : public IDirectInputDevice8A {
public:
    explicit XInputDevice(int device) : device_(device) {
        for (auto& r : range_) { r[0] = 0; r[1] = 65535; }
    }

    // a pad's state in this device's layout and axis ranges
    static void StateOf(const XPadState& s, DIJOYSTATE2* js, const LONG (&range_)[kAxes][2]) {
        memset(js, 0, sizeof(*js));
        js->lX = Scale(s.thumbLX, 32768, range_[0][0], range_[0][1]);
        js->lY = Scale(-s.thumbLY - 1, 32768, range_[1][0], range_[1][1]);
        // Windows' DirectInput view of an Xbox pad: both triggers share Z (LT pushes one way, RT the other)
        js->lZ = Scale(s.leftTrigger - s.rightTrigger, 255, range_[2][0], range_[2][1]);
        for (int i = 0; i < 2; ++i) {
            const LONG amount = i == 0 ? s.rightTrigger : s.leftTrigger;
            const auto& r = range_[5 + i];
            js->rglSlider[i] = r[0] + static_cast<LONG>((static_cast<int64_t>(r[1]) - r[0]) * amount / 255);
        }
        js->lRx = Scale(s.thumbRX, 32768, range_[3][0], range_[3][1]);
        js->lRy = Scale(-s.thumbRY - 1, 32768, range_[4][0], range_[4][1]);
        js->rgdwPOV[0] = PovFromDpad(s.buttons);
        js->rgdwPOV[1] = js->rgdwPOV[2] = js->rgdwPOV[3] = 0xFFFFFFFF;
        static const WORD order[] = {XB_A, XB_B, XB_X, XB_Y, XB_LB, XB_RB, XB_BACK, XB_START, XB_LTHUMB, XB_RTHUMB};
        for (int b = 0; b < 10; ++b)
            js->rgbButtons[b] = (s.buttons & order[b]) ? 0x80 : 0;
        js->rgbButtons[10] = s.leftTrigger > triggerDeadZone ? 0x80 : 0;
        js->rgbButtons[11] = s.rightTrigger > triggerDeadZone ? 0x80 : 0;
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, LPVOID* out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDirectInputDevice8A) return E_NOINTERFACE;
        *out = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG n = InterlockedDecrement(&refs_);
        if (!n) delete this;
        return n;
    }

    // IDirectInputDevice8A
    HRESULT STDMETHODCALLTYPE GetCapabilities(LPDIDEVCAPS caps) override {
        if (!caps) return E_POINTER;
        DWORD size = caps->dwSize ? caps->dwSize : sizeof(DIDEVCAPS);
        memset(caps, 0, size);
        caps->dwSize = size;
        caps->dwFlags = DIDC_ATTACHED;
        caps->dwDevType = DI8DEVTYPE_GAMEPAD | (DI8DEVTYPEGAMEPAD_STANDARD << 8) | DIDEVTYPE_HID;
        caps->dwAxes = kAxes;
        caps->dwButtons = kButtons;
        caps->dwPOVs = 1;
        return DI_OK;
    }

    HRESULT STDMETHODCALLTYPE EnumObjects(LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID ref, DWORD flags) override {
        // The game sets the range of every absolute axis and counts force-feedback actuators (none here);
        // the Controls screen lists the buttons.
        if (!cb) return DIERR_INVALIDPARAM;
        DWORD kinds = flags & 0xFF;
        for (const auto& src : kObjects) {
            if (kinds != DIDFT_ALL && !(src.type & kinds)) continue;
            DIDEVICEOBJECTINSTANCEA o = {};
            o.dwSize = sizeof(o);
            FillObject(&o, src);
            if (cb(&o, ref) == DIENUM_STOP) break;
        }
        return DI_OK;
    }

    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID prop, LPDIPROPHEADER hdr) override {
        if (!hdr) return E_POINTER;
        if (&prop == &DIPROP_RANGE) {
            int axis = AxisFromHeader(hdr);
            auto* r = reinterpret_cast<DIPROPRANGE*>(hdr);
            r->lMin = range_[axis < 0 ? 0 : axis][0];
            r->lMax = range_[axis < 0 ? 0 : axis][1];
            return DI_OK;
        }
        if (&prop == &DIPROP_BUFFERSIZE) {
            reinterpret_cast<DIPROPDWORD*>(hdr)->dwData = bufferSize_;
            return DI_OK;
        }
        if (&prop == &DIPROP_DEADZONE || &prop == &DIPROP_SATURATION) {
            reinterpret_cast<DIPROPDWORD*>(hdr)->dwData = &prop == &DIPROP_DEADZONE ? 0 : 10000;
            return DI_OK;
        }
        return DIERR_UNSUPPORTED;
    }

    HRESULT STDMETHODCALLTYPE SetProperty(REFGUID prop, LPCDIPROPHEADER hdr) override {
        if (&prop == &DIPROP_RANGE && hdr) {
            auto* r = reinterpret_cast<const DIPROPRANGE*>(hdr);
            int axis = AxisFromHeader(hdr);               // -1: whole device
            for (int a = 0; a < kAxes; ++a)
                if (axis < 0 || axis == a) { range_[a][0] = r->lMin; range_[a][1] = r->lMax; }
        }
        if (&prop == &DIPROP_BUFFERSIZE && hdr) bufferSize_ = reinterpret_cast<const DIPROPDWORD*>(hdr)->dwData;
        return DI_OK;
    }

    HRESULT STDMETHODCALLTYPE Acquire() override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Unacquire() override {
        AcquireSRWLockExclusive(&g_routeLock);
        const int pad = SeatPad(device_);
        if (pad >= 0) WriteMotors(pad, 0, 0);
        ReleaseSRWLockExclusive(&g_routeLock);
        return DI_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDeviceState(DWORD size, LPVOID data) override {
        if (!data || size < sizeof(DIJOYSTATE)) return DIERR_INVALIDPARAM;
        DIJOYSTATE2 js;
        ReadState(&js);
        memset(data, 0, size);
        memcpy(data, &js, size < sizeof(js) ? size : sizeof(js));
        return DI_OK;
    }

    // Buffered input (used by the Controls screen to detect "press a button to bind"): events are the changes
    // between consecutive reads of the pad.
    HRESULT STDMETHODCALLTYPE GetDeviceData(DWORD objSize, LPDIDEVICEOBJECTDATA out, LPDWORD count, DWORD flags) override {
        if (!count) return DIERR_INVALIDPARAM;
        DIJOYSTATE2 js;
        ReadState(&js);
        QueueChanges(js);
        DWORD n = queued_ < *count ? queued_ : *count;
        if (out) {
            for (DWORD i = 0; i < n; ++i)
                memcpy(reinterpret_cast<BYTE*>(out) + i * objSize, &queue_[i],
                       objSize < sizeof(DIDEVICEOBJECTDATA) ? objSize : sizeof(DIDEVICEOBJECTDATA));
        }
        if (!(flags & DIGDD_PEEK)) {
            memmove(queue_, queue_ + n, (queued_ - n) * sizeof(queue_[0]));
            queued_ -= n;
        }
        *count = n;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDataFormat(LPCDIDATAFORMAT) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE SetEventNotification(HANDLE) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetObjectInfo(LPDIDEVICEOBJECTINSTANCEA o, DWORD obj, DWORD how) override {
        if (!o) return E_POINTER;
        const PadObject* src = FindObject(obj, how);
        if (!src) return DIERR_OBJECTNOTFOUND;
        FillObject(o, *src);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceInfo(LPDIDEVICEINSTANCEA info) override {
        if (!info) return E_POINTER;
        FillDeviceInstance(info, device_);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE, DWORD, REFGUID) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE CreateEffect(REFGUID, LPCDIEFFECT, LPDIRECTINPUTEFFECT*, LPUNKNOWN) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumEffects(LPDIENUMEFFECTSCALLBACKA, LPVOID, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetEffectInfo(LPDIEFFECTINFOA, REFGUID) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetForceFeedbackState(LPDWORD) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE EnumCreatedEffectObjects(LPDIENUMCREATEDEFFECTOBJECTSCALLBACK, LPVOID, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Escape(LPDIEFFESCAPE) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE Poll() override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE SendDeviceData(DWORD, LPCDIDEVICEOBJECTDATA, LPDWORD, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE EnumEffectsInFile(LPCSTR, LPDIENUMEFFECTSINFILECALLBACK, LPVOID, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE WriteEffectToFile(LPCSTR, DWORD, LPDIFILEEFFECT, DWORD) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE BuildActionMap(LPDIACTIONFORMATA, LPCSTR, DWORD) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE SetActionMap(LPDIACTIONFORMATA, LPCSTR, DWORD) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetImageInfo(LPDIDEVICEIMAGEINFOHEADERA) override { return DIERR_UNSUPPORTED; }

private:
    static int AxisFromHeader(LPCDIPROPHEADER hdr) {
        const auto* object = FindObject(hdr->dwObj, hdr->dwHow);
        if (object) {
            for (int i = 0; i < kAxes; ++i)
                if (axisOffsets[i] == object->ofs) return i;
        }
        return -1;
    }

    void ReadState(DIJOYSTATE2* js) {
        if (!polled_) { g_log("Game polling virtual pad %d", device_ + 1); polled_ = true; }
        XPadState pad{};
        XPadState states[kMaxPads]{};
        AcquireSRWLockExclusive(&g_routeLock);
        RefreshOwners(states, false);
        int source = SeatPad(device_);
        if (!manualSeats) {
            if (captureSlot >= 2 && device_ == 1) {
                source = physicalPads[captureSlot];
            } else if (gameInput) {
                const int flow = *reinterpret_cast<const int*>(0x77A920);
                const int solo = DefaultSoloSlot();
                if (flow == 6 && *reinterpret_cast<const int*>(0x78A320) != 2) {
                    source = device_ == 0 && solo >= 0 ? physicalPads[solo] : -1;
                } else if (flow != 6 && device_ == (captureSlot == 0 ? 1 : 0) &&
                           solo >= 0 && solo != captureSlot &&
                           (solo >= kVirtualDevices || captureSlot >= kVirtualDevices)) {
                    // Use the spare scanner for menu navigation, keeping the
                    // configuration editor's input exclusive to the selected pad.
                    source = physicalPads[solo];
                }
            }
        }
        if (source >= 0 && g_present[source]) pad = states[source];
        if (gameInput && manualSeats && splitTrackInput && device_ == 0 &&
            *reinterpret_cast<const int*>(0x77A920) == 3 &&
            *reinterpret_cast<const int*>(0x777B4C) == 4) MergeTrackInput(pad, states);
        if (generation_ != captureGeneration) {
            generation_ = captureGeneration;
            queued_ = 0;
            haveLast_ = false;
        }
        ReleaseSRWLockExclusive(&g_routeLock);
        StateOf(pad, js, range_);
    }

    void Push(DWORD ofs, DWORD value) {
        if (queued_ >= kQueue || queued_ >= bufferSize_) return;   // overflow: drop like DirectInput
        DIDEVICEOBJECTDATA& e = queue_[queued_++];
        memset(&e, 0, sizeof(e));
        e.dwOfs = ofs;
        e.dwData = value;
        e.dwTimeStamp = GetTickCount();
        e.dwSequence = ++sequence_;
    }

    void QueueChanges(const DIJOYSTATE2& js) {
        if (!haveLast_) { last_ = js; haveLast_ = true; return; }
        LONG* was = &last_.lX;
        const LONG* now = &js.lX;
        for (int a = 0; a < kAxes; ++a) {
            const int index = axisOffsets[a] / sizeof(LONG);
            LONG span = range_[a][1] - range_[a][0];
            if (labs(now[index] - was[index]) <= span / 64) continue;
            Push(axisOffsets[a], static_cast<DWORD>(now[index]));
            was[index] = now[index];
        }
        if (js.rgdwPOV[0] != last_.rgdwPOV[0]) Push(0x20, js.rgdwPOV[0]);
        last_.rgdwPOV[0] = js.rgdwPOV[0];
        for (int b = 0; b < kButtons; ++b)
            if (js.rgbButtons[b] != last_.rgbButtons[b]) Push(0x30 + b, js.rgbButtons[b]);
        memcpy(last_.rgbButtons, js.rgbButtons, kButtons);
    }

    static DWORD PovFromDpad(WORD b) {
        bool up = b & XB_DPAD_UP, down = b & XB_DPAD_DOWN, left = b & XB_DPAD_LEFT, right = b & XB_DPAD_RIGHT;
        if (up && right) return 4500;
        if (right && down) return 13500;
        if (down && left) return 22500;
        if (left && up) return 31500;
        if (up) return 0;
        if (right) return 9000;
        if (down) return 18000;
        if (left) return 27000;
        return 0xFFFFFFFF;
    }

    static constexpr DWORD kQueue = 64;
    LONG refs_ = 1;
    int device_;
    bool polled_ = false;
    unsigned generation_ = 0;
    LONG range_[kAxes][2];
    DWORD bufferSize_ = kQueue;          // DIPROP_BUFFERSIZE (games may not set it)
    DIDEVICEOBJECTDATA queue_[kQueue];
    DWORD queued_ = 0, sequence_ = 0;
    DIJOYSTATE2 last_ = {};
    bool haveLast_ = false;
};

// ---------------------------------------------------------------- IDirectInput8A wrapping
using CreateInput = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, void**, IUnknown*);
CreateInput originalCreate;
INIT_ONCE backendOnce = INIT_ONCE_STATIC_INIT;

BOOL CALLBACK StartBackends(PINIT_ONCE, void*, void**) {
    for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput9_1_0.dll", L"xinput1_3.dll"}) {
        HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (m) {
            g_xinputGetState = reinterpret_cast<XInputGetStateFn>(GetProcAddress(m, "XInputGetState"));
            if (g_xinputGetState) {
                g_xinputSetState = reinterpret_cast<SetXInputMotors>(GetProcAddress(m, "XInputSetState"));
                break;
            }
            FreeLibrary(m);
        }
    }
    WgiInstall(g_log);
    if (g_nativeSony) StartSonyPads(g_log);
    return TRUE;
}

// Only the interface requested by Speed.exe is wrapped. Other consumers of
// dinput8.dll (including the ASI loader) keep their original COM interfaces.
class GameInput final : public IDirectInput8A {
    IDirectInput8A* real_;
    LONG refs_ = 1;
public:
    explicit GameInput(IDirectInput8A* real) : real_(real) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid != IID_IUnknown && iid != IID_IDirectInput8A) return real_->QueryInterface(iid, out);
        *out = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n = InterlockedDecrement(&refs_);
        if (!n) { real_->Release(); delete this; }
        return n;
    }
    HRESULT STDMETHODCALLTYPE CreateDevice(REFGUID id, IDirectInputDevice8A** out, IUnknown* outer) override {
        int slot = PadIndexFromGuid(id);
        if (slot < 0) return real_->CreateDevice(id, out, outer);
        if (!out) return E_POINTER;
        *out = nullptr;
        if (slot >= VisibleSlots()) return DIERR_DEVICENOTREG;
        if (outer) return CLASS_E_NOAGGREGATION;
        *out = new (std::nothrow) XInputDevice(slot);
        return *out ? DI_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE EnumDevices(DWORD type, LPDIENUMDEVICESCALLBACKA cb, void* ref, DWORD flags) override {
        if (type != DI8DEVCLASS_GAMECTRL) return real_->EnumDevices(type, cb, ref, flags);
        if (!cb) return DIERR_INVALIDPARAM;
        if (flags & DIEDFL_FORCEFEEDBACK) return DI_OK;
        InitOnceExecuteOnce(&backendOnce, StartBackends, nullptr, nullptr);
        const int count = VisibleSlots();
        for (int i = 0; i < count; ++i) {
            DIDEVICEINSTANCEA info = {};
            FillDeviceInstance(&info, i);
            if (cb(&info, ref) == DIENUM_STOP) break;
        }
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceStatus(REFGUID id) override {
        int slot = PadIndexFromGuid(id);
        if (slot < 0) return real_->GetDeviceStatus(id);
        return slot < VisibleSlots() ? DI_OK : DI_NOTATTACHED;
    }
    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND w, DWORD flags) override { return real_->RunControlPanel(w, flags); }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE h, DWORD v) override { return real_->Initialize(h, v); }
    HRESULT STDMETHODCALLTYPE FindDevice(REFGUID c, LPCSTR n, GUID* id) override { return real_->FindDevice(c, n, id); }
    HRESULT STDMETHODCALLTYPE EnumDevicesBySemantics(LPCSTR u, DIACTIONFORMATA* a, LPDIENUMDEVICESBYSEMANTICSCBA cb,
                                                     void* ref, DWORD flags) override {
        return real_->EnumDevicesBySemantics(u, a, cb, ref, flags);
    }
    HRESULT STDMETHODCALLTYPE ConfigureDevices(LPDICONFIGUREDEVICESCALLBACK cb, DICONFIGUREDEVICESPARAMSA* p,
                                               DWORD flags, void* ref) override {
        return real_->ConfigureDevices(cb, p, flags, ref);
    }
};

HRESULT WINAPI CreateGameInput(HINSTANCE h, DWORD v, REFIID iid, void** out, IUnknown* outer) {
    HRESULT hr = originalCreate(h, v, iid, out, outer);
    if (FAILED(hr) || !out || !*out || iid != IID_IDirectInput8A || outer) return hr;
    auto wrapper = new (std::nothrow) GameInput(static_cast<IDirectInput8A*>(*out));
    if (wrapper) *out = wrapper;
    return hr;
}
}  // namespace

bool ConvertSplitPad(IDirectInputDevice8A* model, const XINPUT_STATE& pad, DIJOYSTATE2& result) {
    if (!model) return false;
    LONG ranges[kAxes][2];
    for (int i = 0; i < kAxes; ++i) {
        DIPROPRANGE range = {{sizeof(range), sizeof(range.diph), axisOffsets[i], DIPH_BYOFFSET}};
        if (FAILED(model->GetProperty(DIPROP_RANGE, &range.diph))) return false;
        ranges[i][0] = range.lMin;
        ranges[i][1] = range.lMax;
    }
    XPadState state;
    static_assert(sizeof(state) == sizeof(pad));
    memcpy(&state, &pad, sizeof(state));
    XInputDevice::StateOf(state, &result, ranges);
    return true;
}

void BeginSplitJoin() {
    InitOnceExecuteOnce(&backendOnce, StartBackends, nullptr, nullptr);
    AcquireSRWLockExclusive(&g_routeLock);
    XPadState states[kMaxPads]{};
    RefreshOwners(states, true);
    for (int pad : physicalPads) {
        if (pad < 0) continue;
        WriteMotors(pad, 0, 0);
        if (IsDs(pad)) SetSonyPlayerLights(pad - kDsFirst, -1);
    }
    std::fill(std::begin(seatPads), std::end(seatPads), -1);
    manualSeats = true;
    splitTrackInput = false;
    keyboardOwner = -1;

    primeJoin = true;
    ReleaseSRWLockExclusive(&g_routeLock);
}

void EndSplitJoin() {
    AcquireSRWLockExclusive(&g_routeLock);
    if (manualSeats) {
        for (int slot = 0; slot < kSplitPadPositions; ++slot) {
            const int pad = physicalPads[slot];
            if (pad >= 0) {
                WriteMotors(pad, 0, 0);
                if (IsDs(pad)) SetSonyPlayerLights(pad - kDsFirst, slot);
            }
        }
        std::fill(std::begin(seatPads), std::end(seatPads), -1);
    }
    manualSeats = false;
    splitTrackInput = false;
    keyboardOwner = -1;
    ReleaseSRWLockExclusive(&g_routeLock);
}

void EnableSplitTrackInput() {
    AcquireSRWLockExclusive(&g_routeLock);
    splitTrackInput = manualSeats;
    primeTrackInput = true;
    std::fill(std::begin(heldTrackButtons), std::end(heldTrackButtons), 0);
    ReleaseSRWLockExclusive(&g_routeLock);
}

// -2 selects the original automatic keyboard fallback outside a joined session.
int SplitKeyboardSeat() { return manualSeats ? keyboardOwner : -2; }

int PollSplitJoin(int seat, bool focused) {
    AcquireSRWLockExclusive(&g_routeLock);
    XPadState states[kMaxPads]{};
    RefreshOwners(states, false);
    int candidate = -1;
    bool back = false;
    for (int i = 0; i < kMaxPads; ++i) {
        const WORD buttons = g_present[i] ? states[i].buttons : 0;
        const WORD pressed = buttons & ~joinButtons[i];
        joinButtons[i] = buttons;
        if (!(pressed & (XB_START | XB_B))) continue;
        bool used = false;
        if (std::find(std::begin(physicalPads), std::end(physicalPads), i) == std::end(physicalPads)) continue;
        for (int owner : seatPads) used |= owner == i;
        if (used) continue;  // The claimed player's Back belongs to car selection.
        back |= (pressed & XB_B) != 0;
        if ((pressed & XB_START) && candidate < 0) candidate = i;
    }
    const bool enter = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
    const bool escape = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    int result = 0;
    if (focused && !primeJoin && manualSeats && seat >= 0 && seat < kRaceSeats) {
        if (back || (escape && !escapeHeld)) result = -1;
        else if (candidate >= 0) {
            seatPads[seat] = candidate;
            if (IsDs(candidate)) SetSonyPlayerLights(candidate - kDsFirst, seat);
            g_log("START: pad %d joined as P%d", candidate, seat + 1);
            result = 1;
        } else if (enter && !enterHeld && keyboardOwner < 0) {
            keyboardOwner = seat;
            result = 1;
        }
    }
    enterHeld = enter;
    escapeHeld = escape;
    primeJoin = !focused;
    ReleaseSRWLockExclusive(&g_routeLock);
    return result;
}

void SetRaceRumble(int localPlayers, const XINPUT_VIBRATION (&motors)[4]) {
    AcquireSRWLockExclusive(&g_routeLock);
    const int solo = DefaultSoloSlot();
    for (int slot = 0; slot < kSplitPadPositions; ++slot) {
        const int pad = physicalPads[slot];
        if (pad < 0) continue;
        XINPUT_VIBRATION force{};
        if (localPlayers == 1 && slot == solo) force = motors[0];
        if (localPlayers > 1) {
            for (int seat = 0; seat < localPlayers && seat < kRaceSeats; ++seat) {
                if (SeatPad(seat) == pad) force = motors[seat];
            }
        }
        WriteMotors(pad, force.wLeftMotorSpeed, force.wRightMotorSpeed);
    }

    ReleaseSRWLockExclusive(&g_routeLock);
}

unsigned SplitPositionRevision() {
    AcquireSRWLockShared(&g_routeLock);
    const unsigned revision = positionRevision;
    ReleaseSRWLockShared(&g_routeLock);
    return revision;
}

int SplitSeatPadSlot(int seat) {
    if (seat < 0 || seat >= kRaceSeats) return -1;
    AcquireSRWLockShared(&g_routeLock);
    const int pad = SeatPad(seat);
    const auto end = std::end(physicalPads);
    const auto found = pad < 0 ? end : std::find(std::begin(physicalPads), end, pad);
    const int slot = found == end ? -1 : static_cast<int>(found - physicalPads);
    ReleaseSRWLockShared(&g_routeLock);
    return slot;
}

int SoloSplitPadSlot() {
    if (!g_log) return -1;
    InitOnceExecuteOnce(&backendOnce, StartBackends, nullptr, nullptr);
    XPadState states[kMaxPads]{};
    AcquireSRWLockExclusive(&g_routeLock);
    RefreshOwners(states, false);
    const int slot = DefaultSoloSlot();
    ReleaseSRWLockExclusive(&g_routeLock);
    return slot;
}

bool ReadPhysicalSplitPad(int slot, XINPUT_STATE* out) {
    if (!out) return false;
    *out = {};
    if (slot < 0 || slot >= kSplitPadPositions || !g_log) return false;
    InitOnceExecuteOnce(&backendOnce, StartBackends, nullptr, nullptr);
    XPadState state{};
    const bool present = ReadSlot(slot, state, true);
    static_assert(sizeof(state) == sizeof(*out));
    memcpy(out, &state, sizeof(state));
    return present;
}

void SetSplitBindingCapture(int slot) {
    if (slot < 0 || slot >= kSplitPadPositions) slot = -1;
    AcquireSRWLockExclusive(&g_routeLock);
    if (captureSlot != slot) {
        captureSlot = slot;
        ++captureGeneration;
    }
    ReleaseSRWLockExclusive(&g_routeLock);
}

bool GetSplitPadName(int slot, char* name, size_t capacity) {
    if (!name || !capacity) return false;
    name[0] = '\0';
    if (slot < 0 || slot >= kSplitPadPositions || !g_log) return false;
    InitOnceExecuteOnce(&backendOnce, StartBackends, nullptr, nullptr);
    XPadState states[kMaxPads]{};
    AcquireSRWLockExclusive(&g_routeLock);
    RefreshOwners(states, true);
    int pad = physicalPads[slot];
    if (pad >= 0 && !g_present[pad]) pad = -1;
    ReleaseSRWLockExclusive(&g_routeLock);
    if (pad < 0) return false;
    const char* model = "Gamepad";
    if (IsDs(pad)) {
        model = SonyDisplayName(pad - kDsFirst);
    } else if (int index = WgiIndex(pad); index >= 0) {
        if (WgiLive()) {
            if (!WgiHasTriggers(index)) model = "Xbox 360";
            else if (ReadWgiDisplayName(index, name, capacity)) return true;
            else model = "Xbox Controller";
        } else model = "XInput Controller";
    }
    strncpy_s(name, capacity, model, _TRUNCATE);
    return true;
}

bool ReadSplitPad(int seat, XINPUT_STATE* out) {
    if (!out) return false;
    *out = {};
    if (seat < 0 || seat >= kRaceSeats || !g_log) return false;


    // SkipFE direct race startup can reach the race poll before DI enumeration.
    InitOnceExecuteOnce(&backendOnce, StartBackends, nullptr, nullptr);
    XPadState state{};
    if (ReadSlot(seat, state)) {
        static_assert(sizeof(state) == sizeof(*out));
        memcpy(out, &state, sizeof(state));
        return true;
    }
#ifdef NFSU_SPLIT_QA
    // The QA executable has a deterministic P2 for exercising both garage
    // halves on one keyboard. These bindings are absent from the release ASI.
    if (!manualSeats && seat == 1) {
        const auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
        auto& pad = out->Gamepad;
        if (down(VK_F6)) pad.wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;
        if (down(VK_F7)) pad.wButtons |= XINPUT_GAMEPAD_DPAD_RIGHT;
        if (down(VK_F8)) pad.wButtons |= XINPUT_GAMEPAD_A;
        if (down(VK_F9)) pad.wButtons |= XINPUT_GAMEPAD_B;
        if (down(VK_F10)) pad.wButtons |= XINPUT_GAMEPAD_START;
        pad.bRightTrigger = down(VK_F11) ? 255 : 0;
        pad.bLeftTrigger = down(VK_F12) ? 255 : 0;
        static bool joined;
        if (pad.wButtons || pad.bRightTrigger || pad.bLeftTrigger) joined = true;
        return joined;
    }
#endif
    return false;
}

bool InstallXInputDevices(uintptr_t importSlot, bool nativeSony, PadLog log) {
    auto slot = reinterpret_cast<void**>(importSlot);
    if (!slot || !*slot || !log) return false;
    DWORD old;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) return false;
    gameInput = importSlot == 0x697024;
    g_log = log;
    g_nativeSony = nativeSony;
    originalCreate = reinterpret_cast<CreateInput>(*slot);
    InterlockedExchangePointer(slot, reinterpret_cast<void*>(&CreateGameInput));
    VirtualProtect(slot, sizeof(*slot), old, &old);
    return true;
}

void XPadSetVirtual(int index, bool connected, uint16_t buttons, uint8_t lt, uint8_t rt, int16_t lx, int16_t ly,
                    int16_t rx, int16_t ry) {
    if (index < 0 || index >= kDebugPads) return;
    g_virtualConnected[index] = connected;
    XPadState& v = g_virtual[index];
    ++v.packet;
    v.buttons = buttons; v.leftTrigger = lt; v.rightTrigger = rt;
    v.thumbLX = lx; v.thumbLY = ly; v.thumbRX = rx; v.thumbRY = ry;
}
