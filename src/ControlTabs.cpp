#include "ControlTabs.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <cstring>

namespace {
int visibleTabs;
char currentName[128];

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

// 0x413AF1 visits all six binding records, including disconnected devices.
// Keep the original per-record index so remaps go to the correct profile.
bool __stdcall ShowRecord(const int* type) {
    if (type == reinterpret_cast<const int*>(0x78DBDC)) visibleTabs = 0;
    currentName[0] = '\0';
    const int index = type[-1];
    if (index == -1) return false;
    if (*type == 0x14 || *type == 0x15) {
        const int slot = VirtualPadSlot(index);
        if (slot >= 0 && !GetSplitPadName(slot, currentName, sizeof currentName)) return false;
    }
    ++visibleTabs;
    return true;
}

const uintptr_t addRecord = 0x413AFB;
const uintptr_t nextRecord = 0x413C00;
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
}

bool InstallControlTabs(PadLog log) {
    auto visible = reinterpret_cast<BYTE*>(0x413AF1);
    auto caption = reinterpret_cast<BYTE*>(0x413BCF);
    auto hideUnused = reinterpret_cast<BYTE*>(0x413DAF);
    auto hitTest = reinterpret_cast<BYTE*>(0x4145C1);
    const BYTE stockCaption[] = {0x8B,0x4E,0x1C,0x83,0xE1,0xFD,0x81,0xC9,
                                 0x00,0x00,0x40,0x00,0x89,0x4E,0x1C};
    if (std::memcmp(visible, "\x83\x78\xfc\xff\x0f\x84\x05\x01\x00\x00", 10) ||
        std::memcmp(caption, stockCaption, sizeof stockCaption) ||
        std::memcmp(hideUnused, "\xa1\x04\x65\x73\x00", 5) ||
        std::memcmp(hitTest, "\x8b\x35\x04\x65\x73\x00", 6)) {
        log("Controls: unsupported device tab builder");
        return false;
    }
    auto page = reinterpret_cast<BYTE*>(0x413000);
    DWORD oldProtection, ignored;
    if (!VirtualProtect(page, 0x2000, PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    RelativeBranch(visible, 0xE9, reinterpret_cast<uintptr_t>(&VisitRecord));
    caption[0] = 0x8B;  // mov ecx, esi (FE text object)
    caption[1] = 0xCE;
    RelativeBranch(caption + 2, 0xE8, reinterpret_cast<uintptr_t>(&FinishCaption));
    std::memset(caption + 7, 0x90, sizeof stockCaption - 7);
    const uintptr_t count = reinterpret_cast<uintptr_t>(&visibleTabs);
    std::memcpy(hideUnused + 1, &count, sizeof count);
    std::memcpy(hitTest + 2, &count, sizeof count);
    FlushInstructionCache(GetCurrentProcess(), page, 0x2000);
    VirtualProtect(page, 0x2000, oldProtection, &ignored);
    return true;
}
