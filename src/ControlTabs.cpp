#include "ControlTabs.h"
#include "FrontendVisibility.h"
#include "ExtraPadBindings.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <cstring>

int VirtualPadSlot(int index) {
    if (index < 0 || index >= 2) return -1;
    auto device = reinterpret_cast<IDirectInputDevice8A* const*>(0x71D89C)[index];
    DIDEVICEINSTANCEA info{};
    info.dwSize = sizeof info;
    if (!device || FAILED(device->GetDeviceInfo(&info))) return -1;
    const BYTE slot = info.guidInstance.Data4[0];
    const GUID virtualId = {0x58494E50, 0, 0, {slot}};
    return slot < 2 && IsEqualGUID(info.guidInstance, virtualId) ? slot : -1;
}

namespace {
int visibleTabs;
char currentName[128];
constexpr int recordBytes = 0x270;
bool extraPage;
int nativeTabCount;
int extraSlots[3];
int extraCount;
int hostIndex = -1;
int loadedSlot = -1;
DWORD lastTabDeviceCheck;
unsigned tabRevision;
int captureSlot = -1;
bool primeCapture;
alignas(4) BYTE editedRecord[recordBytes];
const char* const padPackage = "PC_JoyPad_Config.fng";
int& selectedTab = *reinterpret_cast<int*>(0x736344);

BYTE* NativeRecord(int index) {
    return reinterpret_cast<BYTE*>(0x78DAA8) + index * recordBytes;
}

void ListExtraTabs() {
    hostIndex = -1;
    extraCount = 0;
    char name[128];
    for (int index = 0; index < 6; ++index) {
        BYTE* row = NativeRecord(index);
        const int type = *reinterpret_cast<int*>(row + 0x134);
        if ((type == 0x14 || type == 0x15) &&
            VirtualPadSlot(*reinterpret_cast<int*>(row + 0x130)) == 1) hostIndex = index;
    }
    if (hostIndex < 0) return;
    for (int slot = 2; slot < kSplitPadPositions; ++slot)
        if (GetSplitPadName(slot, name, sizeof name)) extraSlots[extraCount++] = slot;
}

BYTE* EditingRecord(BYTE* native) {
    if (!extraPage || hostIndex < 0 || selectedTab < 0 || selectedTab >= extraCount) return native;
    const int slot = extraSlots[selectedTab];
    if (loadedSlot != slot) {
        std::memcpy(editedRecord, NativeRecord(hostIndex), sizeof editedRecord);
        LoadPadBindings(slot, editedRecord);
        loadedSlot = slot;
    }
    return editedRecord;
}

void EndCapture() {
    if (captureSlot < 0) return;
    captureSlot = -1;
    primeCapture = false;
    SetSplitBindingCapture(-1);
}

void __stdcall BeginCapture(BYTE* native) {
    EndCapture();
    if (extraPage && selectedTab >= 0 && selectedTab < extraCount) {
        captureSlot = extraSlots[selectedTab];
    } else {
        const int type = *reinterpret_cast<int*>(native + 0x134);
        if (type == 0x14 || type == 0x15)
            captureSlot = VirtualPadSlot(*reinterpret_cast<int*>(native + 0x130));
    }
    if (captureSlot >= 0) {
        SetSplitBindingCapture(captureSlot);
        primeCapture = true;
    }
}

const uintptr_t stockBeginCapture = 0x407B40;
__declspec(naked) void BeginCaptureHook() {
    __asm {
        push eax
        push eax
        call BeginCapture
        pop eax
        jmp dword ptr [stockBeginCapture]
    }
}

// 0x413AF1 visits all six binding records, including disconnected devices.
// Keep the original per-record index so remaps go to the correct profile.
bool __stdcall ShowRecord(const int* type) {
    const auto base = reinterpret_cast<uintptr_t>(type) - 0x78DBDC;
    if (!base) {
        visibleTabs = 0;
        lastTabDeviceCheck = GetTickCount() - 500;
        if (!extraPage) ListExtraTabs();
        tabRevision = SplitPositionRevision();
    }
    currentName[0] = '\0';
    if (extraPage) {
        const unsigned tab = base / recordBytes;
        if (tab >= static_cast<unsigned>(extraCount)) return false;
        GetSplitPadName(extraSlots[tab], currentName, sizeof currentName);
        ++visibleTabs;
        return true;
    }
    const int index = type[-1];
    if (index == -1) return false;
    if (*type == 0x14 || *type == 0x15) {
        const int slot = VirtualPadSlot(index);
        if (slot >= 0 && !GetSplitPadName(slot, currentName, sizeof currentName)) return false;
    }
    ++visibleTabs;
    nativeTabCount = visibleTabs;
    return true;
}

const uintptr_t addRecord = 0x413AFB;
const uintptr_t nextRecord = 0x413C00;
const uintptr_t continueTabRecord = 0x413B5E;
// The second page's displayed tabs all use the virtual joystick's device
// index for the stock capture machinery. Their actual maps live separately.
__declspec(naked) void TabRecord() {
    __asm {
        mov ebp, [esp+18h]
        cmp extraPage, 0
        je ready
        mov ebp, hostIndex
        mov eax, 1
    ready:
        mov [ecx], eax
        jmp dword ptr [continueTabRecord]
    }
}
__declspec(naked) void VisitRecord() {
    __asm {
        push edx
        push ecx
        push eax
        push eax
        call ShowRecord
        test al, al
        pop eax
        pop ecx
        pop edx
        jz skip
        jmp dword ptr [addRecord]
    skip:
        jmp dword ptr [nextRecord]
    }
}

void __fastcall FinishCaption(BYTE* label) {
    auto& flags = *reinterpret_cast<DWORD*>(label + 0x1C);
    if (currentName[0]) {
        // FE's literal string setter resizes its UTF-16 buffer for long names.
        // Formatting helpers would truncate these objects to 14 characters.
        auto setText = reinterpret_cast<void (__stdcall*)(void*, const char*)>(0x41F060);
        setText(label, currentName);
        flags |= 0x400002;
    } else {
        flags = (flags & ~2u) | 0x400000;
    }
}

void RelativeBranch(BYTE* site, BYTE opcode, uintptr_t target) {
    site[0] = opcode;
    const auto offset = static_cast<uint32_t>(target - reinterpret_cast<uintptr_t>(site + 5));
    std::memcpy(site + 1, &offset, sizeof offset);
}

const uintptr_t changeTab = 0x414620;
void OpenPage(BYTE* screen, bool extras, int tab) {
    extraPage = extras;
    loadedSlot = -1;
    EndCapture();
    // Request the normal package transition even if both pages use the same
    // visual tab number. Construction refreshes the buttons and their scripts.
    selectedTab = -1;
    __asm {
        mov eax, screen
        mov ecx, tab
        call dword ptr [changeTab]
    }
}

bool RefreshExtraDevices(BYTE* screen) {
    const DWORD now = GetTickCount();
    if (now - lastTabDeviceCheck < 500) return false;
    lastTabDeviceCheck = now;
    int previous[3]{};
    const int previousCount = extraCount;
    std::memcpy(previous, extraSlots, sizeof previous);
    const int active = selectedTab >= 0 && selectedTab < extraCount ? extraSlots[selectedTab] : -1;
    ListExtraTabs();
    const bool devicesChanged = tabRevision != SplitPositionRevision();
    tabRevision = SplitPositionRevision();
    const auto package = *reinterpret_cast<const char**>(screen + 0x0C);
    SetFrontendObjectVisible(package, 0xAB01C5FE, extraCount > 0); // TabPageLeft
    SetFrontendObjectVisible(package, 0x0BA94D51, extraCount > 0); // TabPageRight
    if (!extraPage) {
        if (!devicesChanged && (previousCount == 0) == (extraCount == 0)) return false;
        OpenPage(screen, false, selectedTab >= 0 && selectedTab < nativeTabCount ? selectedTab : 0);
        return true;
    }
    if (!devicesChanged && extraCount == previousCount &&
        !std::memcmp(extraSlots, previous, extraCount * sizeof(int))) return false;
    int index = 0;
    for (int i = 0; i < extraCount; ++i)
        if (extraSlots[i] == active) index = i;
    OpenPage(screen, extraCount != 0, index);
    return true;
}

using Notify = void (__thiscall*)(BYTE*, unsigned, BYTE*, void*, void*);
const auto stockNotify = reinterpret_cast<Notify>(0x414350);
void __fastcall ControlEvent(BYTE* screen, void*, unsigned msg, BYTE* sender, void* a, void* b) {
    constexpr unsigned left = 0x9120409E, right = 0xB5971BF1;
    constexpr unsigned back = 0x911AB364, restore = 0xEFEDCBA0;
    if (msg == 0xC98356BA && !screen[0x80] && RefreshExtraDevices(screen)) return;
    if ((msg == left || msg == right) && sender && !screen[0x80]) {
        const unsigned tab = *reinterpret_cast<unsigned*>(sender + 0x10) - 0xCAACCD3B;
        const int count = extraPage ? extraCount : nativeTabCount;
        if (tab < static_cast<unsigned>(count) &&
            ((msg == right && tab + 1 == static_cast<unsigned>(count)) || (msg == left && tab == 0))) {
            if (!extraPage) ListExtraTabs();
            if (extraCount && nativeTabCount) {
                const int targetCount = extraPage ? nativeTabCount : extraCount;
                OpenPage(screen, !extraPage, msg == right ? 0 : targetCount - 1);
                return;
            }
        }
    }
    if (msg == back) {
        if (extraPage) selectedTab = 0;
        extraPage = false;
        loadedSlot = -1;
        EndCapture();
    }
    if (captureSlot >= 0 && !screen[0x80]) EndCapture();
    stockNotify(screen, msg, sender, a, b);
    if (extraPage && msg == restore && loadedSlot >= 2)
        SavePadBindings(loadedSlot, editedRecord);
}

const uintptr_t resumePackage = 0x41463E;
__declspec(naked) void TabPackage() {
    __asm {
        mov edi, [ecx*4+00700FF8h]
        cmp extraPage, 0
        je ready
        mov edi, dword ptr [padPackage]
    ready:
        jmp dword ptr [resumePackage]
    }
}

const uintptr_t resumeCaption = 0x4148A2;
__declspec(naked) void ReadEditingMap() {
    __asm {
        add eax, 0078DAA8h
        push eax
        call EditingRecord
        add esp, 4
        jmp dword ptr [resumeCaption]
    }
}

const uintptr_t resumeDefaults = 0x414951;
__declspec(naked) void ResetEditingMap() {
    __asm {
        add esi, 0078DAA8h
        push esi
        call EditingRecord
        add esp, 4
        mov esi, eax
        jmp dword ptr [resumeDefaults]
    }
}

void __stdcall CaptureMap(BYTE* native) {
    // The game tracks the pending action and gas/brake axis in its real
    // record. Only the shadow is passed to its binding writer on page two.
    BYTE* target = native;
    if (extraPage && hostIndex >= 0 && native == NativeRecord(hostIndex)) target = EditingRecord(native);
    if (primeCapture) {
        // The scanner has now sampled the selected device. Use its real stick
        // positions as the baseline, and let already-held buttons settle.
        primeCapture = false;
        __asm {
            mov eax, native
            call dword ptr [stockBeginCapture]
        }
        return;
    }
    if (target != native) std::memcpy(target + 0x23C, native + 0x23C, 8);
    __asm {
        mov edi, target
        mov eax, 004067D0h
        call eax
    }
    if (target != native) {
        std::memcpy(native + 0x23C, target + 0x23C, 8);
        if (!*reinterpret_cast<int*>(target + 0x23C)) SavePadBindings(loadedSlot, target);
    }
    if (!*reinterpret_cast<int*>(native + 0x23C)) EndCapture();
}

__declspec(naked) void CaptureJoystick() {
    __asm {
        push edi
        call CaptureMap
        ret
    }
}
}

bool InstallControlTabs(PadLog log) {
    auto visible = reinterpret_cast<BYTE*>(0x413AF1);
    auto caption = reinterpret_cast<BYTE*>(0x413BCF);
    auto hideUnused = reinterpret_cast<BYTE*>(0x413DAF);
    auto hitTest = reinterpret_cast<BYTE*>(0x4145C1);
    auto notify = reinterpret_cast<uintptr_t*>(0x6CBF1C);
    auto capture = reinterpret_cast<BYTE*>(0x4065A1);
    auto beginCapture = reinterpret_cast<BYTE*>(0x414212);
    auto tabRecord = reinterpret_cast<BYTE*>(0x413B58);
    auto package = reinterpret_cast<BYTE*>(0x414637);
    auto editing = reinterpret_cast<BYTE*>(0x41489D);
    auto defaults = reinterpret_cast<BYTE*>(0x41494B);
    const BYTE stockCaption[] = {0x8B,0x4E,0x1C,0x83,0xE1,0xFD,0x81,0xC9,
                                 0x00,0x00,0x40,0x00,0x89,0x4E,0x1C};
    if (*notify != reinterpret_cast<uintptr_t>(stockNotify) ||
        std::memcmp(capture, "\xe8\x2a\x02\x00\x00", 5) ||
        std::memcmp(beginCapture, "\xe8\x29\x39\xff\xff", 5) ||
        std::memcmp(tabRecord, "\x8b\x6c\x24\x18\x89\x01", 6) ||
        std::memcmp(package, "\x8b\x3c\x8d\xf8\x0f\x70\x00", 7) ||
        std::memcmp(editing, "\x05\xa8\xda\x78\x00", 5) ||
        std::memcmp(defaults, "\x81\xc6\xa8\xda\x78\x00", 6) ||
        std::memcmp(visible, "\x83\x78\xfc\xff\x0f\x84\x05\x01\x00\x00", 10) ||
        std::memcmp(caption, stockCaption, sizeof stockCaption) ||
        std::memcmp(hideUnused, "\xa1\x04\x65\x73\x00", 5) ||
        std::memcmp(hitTest, "\x8b\x35\x04\x65\x73\x00", 6)) {
        log("Controls: unsupported device tab builder");
        return false;
    }
    auto page = reinterpret_cast<BYTE*>(0x413000);
    DWORD oldProtection, ignored;
    if (!VirtualProtect(page, 0x2000, PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    DWORD oldNotify, oldCapture;
    if (!VirtualProtect(notify, sizeof(*notify), PAGE_READWRITE, &oldNotify)) {
        VirtualProtect(page, 0x2000, oldProtection, &ignored);
        return false;
    }
    if (!VirtualProtect(capture, 5, PAGE_EXECUTE_READWRITE, &oldCapture)) {
        VirtualProtect(notify, sizeof(*notify), oldNotify, &ignored);
        VirtualProtect(page, 0x2000, oldProtection, &ignored);
        return false;
    }
    *notify = reinterpret_cast<uintptr_t>(&ControlEvent);
    RelativeBranch(capture, 0xE8, reinterpret_cast<uintptr_t>(&CaptureJoystick));
    RelativeBranch(beginCapture, 0xE8, reinterpret_cast<uintptr_t>(&BeginCaptureHook));
    RelativeBranch(tabRecord, 0xE9, reinterpret_cast<uintptr_t>(&TabRecord));
    RelativeBranch(package, 0xE9, reinterpret_cast<uintptr_t>(&TabPackage));
    RelativeBranch(editing, 0xE9, reinterpret_cast<uintptr_t>(&ReadEditingMap));
    RelativeBranch(defaults, 0xE9, reinterpret_cast<uintptr_t>(&ResetEditingMap));
    RelativeBranch(visible, 0xE9, reinterpret_cast<uintptr_t>(&VisitRecord));
    caption[0] = 0x8B;  // mov ecx, esi (FE text object)
    caption[1] = 0xCE;
    RelativeBranch(caption + 2, 0xE8, reinterpret_cast<uintptr_t>(&FinishCaption));
    std::memset(caption + 7, 0x90, sizeof stockCaption - 7);
    const uintptr_t count = reinterpret_cast<uintptr_t>(&visibleTabs);
    std::memcpy(hideUnused + 1, &count, sizeof count);
    std::memcpy(hitTest + 2, &count, sizeof count);
    FlushInstructionCache(GetCurrentProcess(), page, 0x2000);
    FlushInstructionCache(GetCurrentProcess(), capture, 5);
    VirtualProtect(capture, 5, oldCapture, &ignored);
    VirtualProtect(notify, sizeof(*notify), oldNotify, &ignored);
    VirtualProtect(page, 0x2000, oldProtection, &ignored);
    return true;
}
