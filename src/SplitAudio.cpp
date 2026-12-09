#include "SplitAudio.h"
#include "FourPlayersRace.h"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace {
PadLog audioLog;

template<class T> T& Field(BYTE* object, size_t offset) {
    return *reinterpret_cast<T*>(object + offset);
}

BYTE* LocalCar(int seat) {
    auto player = static_cast<BYTE*>(FourPlayerAt(seat));
    return player ? Field<BYTE*>(player, 4) : nullptr;
}

bool EngineBlown(BYTE* car) {
    bool blown;
    __asm {
        mov eax, car
        mov edx, 0042A690h
        call edx
        mov blown, al
    }
    return blown;
}

// The stock race sound controller checks only its first two listener cars.
// Feed the same one-shot engine failure cue for each additional local.
void __cdecl UpdateExtraDragEngineSounds(BYTE* controller) {
    static bool announced[2]{};
    if (!FourPlayersActive() || !*reinterpret_cast<const BYTE*>(0x78A344)) {
        std::fill(std::begin(announced), std::end(announced), false);
        return;
    }

    const int phase = Field<int>(controller, 0x1C8);
    const bool playing = Field<int>(controller, 0x1B0) == 4 && phase > 18 && phase <= 25;
    for (int seat = 2; seat < 4; ++seat) {
        auto car = LocalCar(seat);
        bool& played = announced[seat - 2];
        if (!car || !EngineBlown(car)) {
            played = false;
            continue;
        }
        // The native engine failure cue yields to the totaled-car cue.
        if (!playing || played || car[0x874]) continue;

        bool queued;
        __asm {
            mov eax, controller
            xor edi, edi
            mov edx, 00538170h
            call edx
            mov queued, al
        }
        if (queued) {
            played = true;
            audioLog("Split audio: queued blown engine cue for P%d", seat + 1);
        }
    }
}

__declspec(naked) void UpdateDragEngineSoundsHook() {
    __asm {
        mov eax, 005381B0h
        call eax
        pushfd
        pushad
        push esi
        call UpdateExtraDragEngineSounds
        add esp, 4
        popad
        popfd
        ret
    }
}

int __cdecl AudioRosterSize() {
    const int seats = ExpandedRaceRosterSize();
    return seats ? seats : *reinterpret_cast<const int*>(0x78A320);
}

// Bank loading precedes creation of the expanded player objects.
__declspec(naked) void AudioRosterSizeHook() {
    __asm {
        pushad
        call AudioRosterSize
        mov [esp+18h], eax
        popad
        ret
    }
}

bool ExtraLocalCar(BYTE* car) {
    if (!FourPlayersActive()) return false;
    const auto spec = Field<const BYTE*>(car, 0x14);
    return spec && (spec[1] == 2 || spec[1] == 3) && !spec[0x734] &&
           *reinterpret_cast<const int*>(spec + 4) == 1;
}

void* __cdecl CreateLocalCarVoice(BYTE* manager, BYTE* car) {
    if (!ExtraLocalCar(car)) {
        void* voice;
        __asm {
            mov esi, manager
            mov ecx, car
            mov eax, 051D510h
            call eax
            mov voice, eax
        }
        return voice;
    }

    // Expanded local races reserve the opponent slots for the extra local
    // voices. The mixer already updates and destroys those slots natively.
    const int primary = Field<int>(manager, 0xCC);
    int& count = Field<int>(manager, 0xE0);
    if (primary != 2 || unsigned(count) >= 2) return nullptr;
    auto& slot = Field<BYTE*>(manager, 0xD0 + count * sizeof(void*));
    if (slot) return nullptr;
    auto storage = reinterpret_cast<void* (__cdecl*)(size_t)>(0x67121A)(0x1FA0);
    if (!storage) return nullptr;
    auto voice = reinterpret_cast<BYTE* (__stdcall*)(void*)>(0x525C10)(storage);
    slot = voice;
    const auto methods = Field<void**>(voice, 0);
    reinterpret_cast<void (__thiscall*)(BYTE*, BYTE*, int)>(methods[0x2C / 4])(voice, car, primary + count);
    auto spatial = voice + 0x20;
    const auto spatialMethods = Field<void**>(spatial, 0);
    reinterpret_cast<void (__thiscall*)(BYTE*, const void*)>(spatialMethods[0x10 / 4])(
        spatial, reinterpret_cast<void*>(0x6F41F0));
    reinterpret_cast<void (__thiscall*)(BYTE*)>(spatialMethods[0x24 / 4])(spatial);
    ++count;
    reinterpret_cast<void (__thiscall*)(BYTE*)>(methods[0x34 / 4])(voice);
    audioLog("Split audio: created local engine voice for P%d (channel %d)",
             Field<const BYTE*>(car, 0x14)[1] + 1, primary + count - 1);
    return voice;
}

__declspec(naked) void CreateLocalCarVoiceHook() {
    __asm {
        push ecx
        push esi
        call CreateLocalCarVoice
        add esp, 8
        ret
    }
}

bool __cdecl OwnEngineBankLoaded(BYTE* manager, BYTE* voice, BYTE* car) {
    if (!ExtraLocalCar(car)) return false;
    const int bankModel = Field<int>(voice, 0x1EF4);
    const int tuning = Field<int>(voice, 0x1EFC);
    const int loaded = (std::min)({32, Field<int>(manager, 0x78), Field<int>(manager, 0x7C)});
    for (int index = 0; index < loaded; ++index) {
        auto bank = manager + 0x1E8 + index * 0x1C;
        if (Field<int>(bank, 0) == 0xC && Field<int>(bank, 4) == tuning &&
            Field<int>(bank, 8) == bankModel) return true;
    }
    return false;
}

__declspec(naked) void EngineBankHook() {
    __asm {
        pushad
        push ebx
        push ebp
        push ecx
        call OwnEngineBankLoaded
        add esp, 12
        test al, al
        popad
        jnz ownBank
        mov eax, [ecx+68h]
        test eax, eax
        mov edi, [ecx+6Ch]
        push 05264CCh
        ret
    ownBank:
        push 0526526h
        ret
    }
}

float DistanceSquared(const float* a, const float* b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

BYTE* __cdecl NearestLocalCar(const float* position) {
    if (!FourPlayersActive() || !position) return nullptr;
    BYTE* nearest = nullptr;
    float bestDistance = 0.f;
    for (int seat = 0; seat < 4; ++seat) {
        auto car = LocalCar(seat);
        if (!car) continue;
        const float distance = DistanceSquared(position, reinterpret_cast<const float*>(car + 0x60));
        if (!nearest || distance < bestDistance) {
            nearest = car;
            bestDistance = distance;
        }
    }
    return nearest;
}

__declspec(naked) void NearestLocalCarHook() {
    __asm {
        pushad
        push eax
        call NearestLocalCar
        add esp, 4
        test eax, eax
        jz stock
        mov [esp+1Ch], eax
        popad
        ret
    stock:
        popad
        mov ecx, ds:[007361C4h]
        push 05328B6h
        ret
    }
}

__declspec(naked) void NativeSpatialUpdate() {
    __asm {
        push ebx
        push esi
        mov esi, ecx
        mov eax, [esi+204h]
        push 052EA0Ah
        ret
    }
}

int __fastcall UpdateSpatialSound(BYTE* sound, void*, const float* position, const float* velocity) {
    const auto update = reinterpret_cast<int (__thiscall*)(BYTE*, const float*, const float*)>(NativeSpatialUpdate);
    auto& context = Field<BYTE*>(sound, 0x204);
    if (!context || !FourPlayersActive()) return update(sound, position, velocity);
    auto car = NearestLocalCar(position ? position : reinterpret_cast<const float*>(sound + 0xE0));
    if (!car || !ExtraLocalCar(car)) return update(sound, position, velocity);

    auto player = Field<BYTE*>(car, 0x18);
    auto mover = player ? Field<BYTE*>(player, 0x27C) : nullptr;
    auto camera = mover ? Field<BYTE*>(mover, 0x1C) : nullptr;
    if (!camera) return update(sound, position, velocity);

    // The native spatializer keeps per-source arrays sized for two listeners.
    // Give this source a copy of its context with the nearest extra listener
    // in slot 0. No global listener state or native array size changes here.
    alignas(16) BYTE listener[0x190];
    std::memcpy(listener, context, sizeof listener);
    Field<BYTE*>(listener, 0x60) = camera;
    Field<BYTE*>(listener, 0x168) = car;
    Field<int>(listener, 0x188) = 0;
    auto previous = context;
    context = listener;
    const int result = update(sound, position, velocity);
    context = previous;
    return result;
}
}

bool InstallSplitAudio(PadLog log) {
    struct Patch {
        uintptr_t site;
        BYTE opcode;
        uintptr_t target;
        size_t size;
        BYTE original[10];
        DWORD protection;
    };
    Patch patches[] = {
        {0x51DFF4, 0xE8, reinterpret_cast<uintptr_t>(AudioRosterSizeHook), 6,
         {0x8B, 0x0D, 0x20, 0xA3, 0x78, 0x00}},
        {0x42562B, 0xE8, reinterpret_cast<uintptr_t>(CreateLocalCarVoiceHook), 5,
         {0xE8, 0xE0, 0x7E, 0x0F, 0x00}},
        {0x5264C4, 0xE9, reinterpret_cast<uintptr_t>(EngineBankHook), 8,
         {0x8B, 0x41, 0x68, 0x85, 0xC0, 0x8B, 0x79, 0x6C}},
        {0x5328B0, 0xE9, reinterpret_cast<uintptr_t>(NearestLocalCarHook), 6,
         {0x8B, 0x0D, 0xC4, 0x61, 0x73, 0x00}},
        {0x52EA00, 0xE9, reinterpret_cast<uintptr_t>(UpdateSpatialSound), 10,
         {0x53, 0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x04, 0x02, 0x00, 0x00}},
        {0x5383E0, 0xE8, reinterpret_cast<uintptr_t>(UpdateDragEngineSoundsHook), 5,
         {0xE8, 0xCB, 0xFD, 0xFF, 0xFF}},
    };
    for (const auto& patch : patches)
        if (std::memcmp(reinterpret_cast<const void*>(patch.site), patch.original, patch.size)) {
            log("Split audio: incompatible code at %08X", patch.site);
            return false;
        }
    size_t writable = 0;
    for (auto& patch : patches) {
        if (!VirtualProtect(reinterpret_cast<void*>(patch.site), patch.size,
                            PAGE_EXECUTE_READWRITE, &patch.protection)) break;
        ++writable;
    }
    const bool installed = writable == std::size(patches);
    if (installed) {
        for (const auto& patch : patches) {
            auto site = reinterpret_cast<BYTE*>(patch.site);
            const uint32_t displacement = patch.target - patch.site - 5;
            site[0] = patch.opcode;
            std::memcpy(site + 1, &displacement, sizeof displacement);
            std::memset(site + 5, 0x90, patch.size - 5);
            FlushInstructionCache(GetCurrentProcess(), site, patch.size);
        }
        audioLog = log;
        log("Split audio: extra local engine voices and spatial listeners ready");
    }
    DWORD ignored;
    while (writable) {
        const auto& patch = patches[--writable];
        VirtualProtect(reinterpret_cast<void*>(patch.site), patch.size, patch.protection, &ignored);
    }
    return installed;
}
