#pragma once
// Included only by the x86 QA build. Set NFSU_FOUR_FINISH_TEST=1 along
// with NFSU_SPLIT_TEST=1 and Debug=1 in an isolated game copy. Select four players in game.
// P3, P4, P2 and P1 reach the final lap one at a time. The game must assign
// and retain rank 1..4 in that order. Release builds have no fixture hook.
namespace {
PadLog finishLog;
int nextFinisher;
bool finishVerified;
ULONGLONG nextFinishTime;
constexpr int finishOrder[] = {2, 3, 1, 0};

void ResetFourPlayerFinishFixture() {
    nextFinisher = 0;
    finishVerified = false;
    nextFinishTime = 0;
}

BYTE* RecordOf(BYTE* manager, int seat) {
    auto records = reinterpret_cast<BYTE**>(manager + 0x520);
    for (int i = 0; i < 4; ++i) {
        BYTE* car = records[i] ? *reinterpret_cast<BYTE**>(records[i]) : nullptr;
        if (car && *reinterpret_cast<void**>(car + 0x18) == FourPlayerAt(seat))
            return records[i];
    }
    return nullptr;
}

void BeforeManagerTick(BYTE* manager) {
    if (finishVerified || !FourPlayersActive() || !FourPlayerAt(3) ||
        *reinterpret_cast<int*>(manager) != 4 || *reinterpret_cast<int*>(manager + 0x24) != 4) return;
    ULONGLONG now = GetTickCount64();
    if (!nextFinishTime) nextFinishTime = now + 2500;
    if (now < nextFinishTime) return;

    // Use the same lap test as 0x435A39. The normal manager update assigns
    // the rank, notifies the human racer, and transitions to results.
    if (nextFinisher < 4) {
        int seat = finishOrder[nextFinisher];
        BYTE* rec = RecordOf(manager, seat);
        int laps = *reinterpret_cast<int*>(manager + 0x530);
        if (!rec || laps <= 0 || laps > 127) return;
        rec[9] = static_cast<BYTE>(laps);
        finishLog("Four-player QA: completing final lap for P%d", seat + 1);
        ++nextFinisher;
        nextFinishTime = now + 800;
    }
}

void AfterManagerTick(BYTE* manager) {
    if (finishVerified || nextFinisher != 4 || !FourPlayersActive() ||
        *reinterpret_cast<int*>(manager + 0x24) != 4) return;
    bool match = true;
    for (int ordinal = 0; ordinal < 4; ++ordinal) {
        int seat = finishOrder[ordinal];
        BYTE* rec = RecordOf(manager, seat);
        if (!rec || !*reinterpret_cast<short*>(rec + 0x10)) return;
        int rank = rec[0xC];
        finishLog("Four-player QA: P%d finished in position %d", seat + 1, rank);
        if (rank != ordinal + 1) match = false;
    }
    finishLog("Four-player QA: classification %s", match ? "PASS" : "FAIL");
    finishVerified = true;
}

__declspec(naked) void TickWithFinishFixture() {
    __asm {
        pushad
        push esi
        call BeforeManagerTick
        add esp, 4
        popad
        mov eax, 0435570h
        call eax
        pushad
        push esi
        call AfterManagerTick
        add esp, 4
        popad
        ret
    }
}

bool InstallFourPlayerFinishFixture(PadLog log) {
    char flag[2]{}, direct[2]{};
    if (GetEnvironmentVariableA("NFSU_FOUR_FINISH_TEST", flag, 2) != 1 || flag[0] != '1' ||
        GetEnvironmentVariableA("NFSU_SPLIT_TEST", direct, 2) != 1 || direct[0] != '1') return true;
    auto site = reinterpret_cast<BYTE*>(0x421155);
    if (site[0] != 0xE8 || 0x42115A + *reinterpret_cast<int32_t*>(site + 1) != 0x435570) return false;
    DWORD old, ignored;
    if (!VirtualProtect(site + 1, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    auto displacement = reinterpret_cast<uintptr_t>(TickWithFinishFixture) - 0x42115A;
    std::memcpy(site + 1, &displacement, 4);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    VirtualProtect(site + 1, 4, old, &ignored);
    finishLog = log;
    finishLog("Four-player QA: finish fixture active");
    return true;
}
}
