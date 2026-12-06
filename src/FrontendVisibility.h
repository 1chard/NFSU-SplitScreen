#pragma once
#include <windows.h>

inline void SetFrontendObjectVisible(const char* package, DWORD key, bool visible) {
    // Native FE package helpers recursively update a group's children.
    const DWORD action = visible ? 0x495FC0 : 0x495F70;
    __asm {
        mov esi, package
        mov edi, key
        call action
    }
}
