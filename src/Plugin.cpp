#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <filesystem>
#include "XInputDevices.h"
#include "SplitMenu.h"
#include "SplitRace.h"
#include "SplitControls.h"
#include "ControlTabs.h"
#include "ExtraPadBindings.h"
#include "ControllerPresets.h"
#include "SplitCountdown.h"
#include "SplitAudio.h"
#include "SplitGarage.h"
#include "GameRumble.h"
#include "FourPlayersRace.h"
#include "FourPlayerGarage.h"

namespace {
wchar_t logPath[MAX_PATH];
bool logging;
bool splitReady;
HMODULE splitModule;

void Log(const char* format, ...) {
    if (!logging) return;
    char line[640];
    va_list args;
    va_start(args, format);
    int n = _vsnprintf_s(line, sizeof(line) - 2, _TRUNCATE, format, args);
    va_end(args);
    if (n < 0) n = static_cast<int>(strlen(line));
    line[n++] = '\r';
    line[n++] = '\n';
    HANDLE file = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written;
        WriteFile(file, line, n, &written, nullptr);
        CloseHandle(file);
    }
}

void Install(HMODULE self) {
    wchar_t ini[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(self, ini, MAX_PATH);
    if (!len || len >= MAX_PATH) return;
    wchar_t* ext = wcsrchr(ini, L'.');
    if (!ext || wcslen(ext) != 4) return;
    wcscpy_s(ext, 5, L".ini");
    wcscpy_s(logPath, ini);
    wcscpy_s(logPath + (ext - ini), 5, L".log");
    const UINT legacyLog = GetPrivateProfileIntW(L"INPUT", L"Log", 0, ini);
    logging = GetPrivateProfileIntW(L"MAIN", L"Debug", legacyLog, ini) != 0;

    auto base = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    auto pe = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (pe->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 || pe->FileHeader.TimeDateStamp != 0x400721AA ||
        pe->OptionalHeader.SizeOfImage != 0x394368) {
        Log("Unsupported Speed.exe build");
        return;
    }
    // U1 1.4, joystick initialization at 0x418E2A calls this import thunk.
    uintptr_t slot = reinterpret_cast<uintptr_t>(base + 0x297024);
    const BYTE* thunk = base + 0x21DF40;
    uintptr_t target;
    memcpy(&target, thunk + 2, sizeof(target));
    if (thunk[0] != 0xFF || thunk[1] != 0x25 || target != slot) {
        Log("Unrecognized DirectInput8Create thunk");
        return;
    }
    const UINT legacySony = GetPrivateProfileIntW(L"INPUT", L"NativeSony", 1, ini);
    const bool sony = GetPrivateProfileIntW(L"INPUT", L"NativeDualSense", legacySony, ini) != 0;
    if (!InstallXInputDevices(slot, sony, Log)) {
        Log("Input installation failed");
        return;
    }
    Log("Underground 1 input adapter installed");
    if (reinterpret_cast<uintptr_t>(base) != 0x400000) return;
    const bool rumbleByDefault = GetPrivateProfileIntW(L"INPUT", L"Rumble", 1, ini) == 1;
    const int rumbleStrength = static_cast<int>(GetPrivateProfileIntW(L"INPUT", L"RumbleStrength", 100, ini));
    InstallGameRumble(Log, rumbleByDefault, rumbleStrength);

    const int preset = GetPrivateProfileIntW(L"INPUT", L"DefaultControllerPreset", 3, ini);
    InitExtraPadBindings(ini, preset, Log);
    InstallControlTabs(Log);
    InstallControllerPresets(preset, Log);
    if (InstallSplitRace(Log) && InstallSplitControls(Log) && InstallSplitGarage(Log) &&
        InstallSplitCountdown(Log) && InstallSplitMenu(Log)) {
        if (GuardExtraRumblePorts() && InstallFourPlayerInput(Log) && InstallFourPlayerHud(Log) &&
            InstallFourPlayersRace(Log) && InstallFourPlayerGarage(Log)) {
            if (!InstallSplitAudio(Log)) Log("Additional split-screen audio unavailable on this build");
            EnableSplitPlayerSelection();
        } else {
            Log("Additional split-screen players unavailable on this build");
        }
        if (!InstallSplitOpponents(Log)) Log("Split-screen opponents unavailable on this build");
        splitModule = self;
        splitReady = true;
    }
}
}

void RegisterSplitResources(HMODULE, const std::filesystem::path&, PadLog);

// Called by Ultimate ASI Loader outside DllMain.
extern "C" __declspec(dllexport) void InitializeASI() {
    if (!splitReady) return;
    splitReady = false;
    wchar_t exe[MAX_PATH];
    DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length && length < MAX_PATH)
        RegisterSplitResources(splitModule, std::filesystem::path(exe).parent_path(), Log);
}
BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        Install(module);
    }
    return TRUE;
}
