#include "WsfCamera.h"
#include <cstring>

namespace {
void** firstState;
LONG* cameraX;
void* resumeCamera;
void* detectActivity;

// EBX is the joystick state that WSF has just deadzoned. All players still
// feed its last-input-device detection, but only P1 owns its global camera.
__declspec(naked) void StorePrimaryCamera() {
    __asm {
        mov eax, firstState
        cmp ebx, [eax]
        jne secondary
        mov eax, cameraX
        mov [eax], edi
        jmp resumeCamera
    secondary:
        xor eax, eax
        jmp detectActivity
    }
}

bool Patch(BYTE* base) {
    BYTE* load = base + 0x2D9ED;
    BYTE* store = base + 0x2DA74;
    const BYTE getOffset[] = {0x8B,0x88,0x9C,0,0,0,0xA1};
    const BYTE getState[] = {0x8D,0x1C,0x88,0x33,0xC9,0x8B,0x33};
    const BYTE buttons[] = {0x80,0x7C,0x03,0x30,0,0x7C,0x47};
    firstState = reinterpret_cast<void**>(base + 0x170BCC);
    cameraX = reinterpret_cast<LONG*>(base + 0x170868);
    resumeCamera = store + 6;
    detectActivity = base + 0x2DAB6;
    if (std::memcmp(load, getOffset, sizeof getOffset) ||
        std::memcmp(load + 7, &firstState, 4) ||
        std::memcmp(load + 11, getState, sizeof getState) ||
        store[0] != 0x89 || store[1] != 0x3D ||
        std::memcmp(store + 2, &cameraX, 4) ||
        std::memcmp(store + 6, "\x8B\x43\x10\xA3", 4) ||
        std::memcmp(detectActivity, buttons, sizeof buttons)) return false;
    DWORD previous;
    const size_t length = store + 6 - load;
    if (!VirtualProtect(load, length, PAGE_EXECUTE_READWRITE, &previous)) return false;
    // U1 supplies EBP = 0 or 0x110, already a byte offset in DIJOYSTATE2[].
    load[13] = 0x08;  // lea ebx,[eax+ecx] instead of [eax+ecx*4]
    const DWORD relative = reinterpret_cast<DWORD>(&StorePrimaryCamera) -
                           reinterpret_cast<DWORD>(store + 5);
    store[0] = 0xE9;
    std::memcpy(store + 1, &relative, sizeof relative);
    store[5] = 0x90;
    FlushInstructionCache(GetCurrentProcess(), load, length);
    DWORD ignored;
    VirtualProtect(load, length, previous, &ignored);
    return true;
}
}

bool PrepareWsfCamera(PadLog log) {
    auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(L"NFSUnderground.WidescreenFix.asi"));
    if (!base) return true;  // Another ASI can still be loading.
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    auto pe = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (pe->FileHeader.TimeDateStamp != 0x6AA9B331 ||
        pe->OptionalHeader.SizeOfImage != 0x1B6000) return true;
    // First enumeration precedes game polling; initialization also serializes
    // concurrent DirectInput queries against the same process-lifetime ASI.
    static const bool ready = [=] {
        bool ok = Patch(base);
        if (log) log(ok ? "Widescreen Fix dd0d6c9: two joystick states and P1 camera ready"
                        : "Widescreen Fix dd0d6c9: unexpected camera code; using one joystick");
        return ok;
    }();
    return ready;
}
