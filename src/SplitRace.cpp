#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstring>
#include "SplitRace.h"

extern "C" int install_world_views();
void SetGarageViewLog(PadLog logger);

bool InstallSplitRace(PadLog log) {
    SetGarageViewLog(log);
    // The PC install has just one set of scenery IDs and one complete car mesh
    // set. The dormant console path chooses an alternate set for two locals.
    auto scenery = reinterpret_cast<BYTE*>(0x444cd1);
    auto mesh = reinterpret_cast<BYTE*>(0x448fa7);
    const BYTE sceneryBranch[] = {0x83,0x3d,0x20,0xa3,0x78,0x00,0x02,0x75,0x3b};
    const BYTE meshChoice[] = {0x83,0xfa,0x02,0x0f,0x94,0xc0,0x33,0xed};
    if (std::memcmp(scenery - 7, sceneryBranch, sizeof sceneryBranch) ||
        std::memcmp(mesh - 3, meshChoice, sizeof meshChoice)) {
        log("Split race: incompatible scenery or car loader");
        return false;
    }
    DWORD oldScenery, oldMesh, ignored;
    if (!VirtualProtect(scenery, 1, PAGE_EXECUTE_READWRITE, &oldScenery)) return false;
    if (!VirtualProtect(mesh, 3, PAGE_EXECUTE_READWRITE, &oldMesh)) {
        VirtualProtect(scenery, 1, oldScenery, &ignored);
        return false;
    }
    bool ready = install_world_views() != 0;
    if (ready) {
        *scenery = 0xeb;
        const BYTE fullMeshes[] = {0x31, 0xc0, 0x90};
        std::memcpy(mesh, fullMeshes, sizeof fullMeshes);
        FlushInstructionCache(GetCurrentProcess(), scenery, 1);
        FlushInstructionCache(GetCurrentProcess(), mesh, sizeof fullMeshes);
    }
    VirtualProtect(mesh, 3, oldMesh, &ignored);
    VirtualProtect(scenery, 1, oldScenery, &ignored);
    if (!ready) {
        log("Split race: viewport hooks could not attach to this renderer");
        return false;
    }

    // The test route uses the engine's own SkipFE boot parameters. Ordinary
    // launches get their roster and track from the actual frontend selection.
    wchar_t direct[2] = {};
    if (GetEnvironmentVariableW(L"NFSU_SPLIT_TEST", direct, 2) == 1 && direct[0] == L'1') {
        *reinterpret_cast<int*>(0x70095c) = 1001;
        *reinterpret_cast<int*>(0x6f1d48) = 2;
        *reinterpret_cast<int*>(0x734660) = 0;
        *reinterpret_cast<int*>(0x73465c) = 1;
        log("Split race: requested test circuit 1001, two locals");
    }
    log("Split race: horizontal world views ready");
    return true;
}
