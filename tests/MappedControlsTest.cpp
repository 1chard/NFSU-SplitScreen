#include "SplitControlState.h"
#include "ControllerPresetMap.h"
#include <array>
#include <cstdio>

int main() {
    std::array<uint8_t, 6 * 0x270> records{};
    auto device = [&](int row, int index, int type, const ControlState& state) {
        auto p = records.data() + row*0x270;
        std::memcpy(p+0x130, &index, 4);
        std::memcpy(p+0x134, &type, 4);
        std::memcpy(p+8, &state, 12);
    };
    ControlState p1, p2, keys;
    p1.buttons &= ~(1u<<4);
    p1.brake = 193;
    p1.steer = 48;
    p2.buttons &= ~(1u<<9);
    p2.gas = 201;
    p2.steer = 231;
    keys.extraButtons &= ~(1u<<12);
    device(0, 0, 0x13, keys);
    device(1, 1, 0x15, p2);
    device(3, 0, 0x15, p1);
    device(5, -1, 0x15, p2);
    ControlState seats[2];
    ReadControlRecords(records.data(), 0, seats);
    if (seats[0].extraButtons != keys.extraButtons || seats[1].extraButtons != p2.extraButtons)
        return 1;
    p1.extraButtons = keys.extraButtons;
    if (std::memcmp(&seats[0], &p1, sizeof(p1)) || std::memcmp(&seats[1], &p2, sizeof(p2))) return 1;
    puts("Independent mapped buttons, analog values, device order and keyboard passed");

    for (int owner = 0; owner < 2; ++owner) {
        SplitPauseInput pause;
        const int other = 1 - owner;
        const uint32_t remapped = 1u << (7 + owner);
        auto poll = [&](int menuOwner, bool ownerPressed, bool otherPressed) {
            seats[owner] = seats[other] = {};
            if (ownerPressed) seats[owner].buttons &= ~remapped;
            if (otherPressed) {
                seats[other].extraButtons &= ~(1u << 21);
                seats[other].steer = 15;
            }
            pause.Sample(menuOwner, seats);
        };
        poll(-1, true, true);
        if (!pause.AcceptRequest(owner) || pause.AcceptRequest(other)) return 1;
        poll(owner, true, true); // opener held the remapped button on entry
        if (seats[owner].buttons != UINT32_MAX || seats[other].steer != 128) return 1;
        poll(owner, false, false);
        poll(owner, true, true);
        if (seats[owner].buttons & remapped || seats[other].extraButtons != UINT32_MAX) return 1;
        if (pause.AcceptRequest(other) || !pause.AcceptRequest(owner)) return 1;
        poll(-1, true, true); // resume while both continue holding buttons
        if (seats[owner].buttons != UINT32_MAX || seats[other].extraButtons != UINT32_MAX) return 1;
        poll(-1, false, false);
        poll(-1, true, true);
        if (seats[owner].buttons & remapped || seats[other].extraButtons == UINT32_MAX) return 1;
        if (!pause.AcceptRequest(other)) return 1;
    }
    puts("P1/P2 pause ownership, menu input, simultaneous pause and release after resume passed");

    ControlState four[4]{};
    four[2].gas = 196;
    four[3].steer = 19;
    ReadControlRecords(records.data(), 3, four);
    if (four[2].gas != 196 || four[3].steer != 19 || four[3].extraButtons != keys.extraButtons ||
        four[0].extraButtons != UINT32_MAX || four[1].gas != 201) return 1;
    for (int player = 2; player < 4; ++player) {
        SplitPauseInput pause;
        pause.Sample(-1, four);
        if (!pause.AcceptRequest(player) || pause.AcceptRequest(player ^ 1)) return 1;
        pause.Sample(player, four);
        if (!pause.AcceptRequest(player) || four[player ^ 1].steer != 128) return 1;
    }
    puts("Four input states, keyboard on P4 and extra-player pause ownership passed");

    using namespace ControllerPreset;
    alignas(int) uint8_t config[0x270]{};
    auto* bindings = Bindings(config);
    bindings[0] = ChangeCamera;
    bindings[32] = 20;
    ApplyControllerPreset(config, 0);
    if (bindings[0] != ChangeCamera) return 1;
    ApplyControllerPreset(config, 1);
    if (bindings[A] != Throttle || bindings[RightTrigger] != ShiftUp || Enabled(config)[combined]) return 1;
    Signs(config)[gas] = 2;
    Enabled(config)[combined] = Enabled(config)[combined + 1] = 1;
    RemoveLegacyPresetStickPedals(config);
    if (Enabled(config)[combined] || Enabled(config)[combined + 1] || bindings[A] != Throttle) return 1;
    Enabled(config)[combined] = Enabled(config)[combined + 1] = 1;
    RemoveLegacyPresetStickPedals(config);
    if (!Enabled(config)[combined]) return 1; // An ordinary manual bind survives.
    ApplyControllerPreset(config, 3);
    if (Enabled(config)[combined] || !Enabled(config)[gas] || !Enabled(config)[brake] || bindings[32] != 20) return 1;
    puts("Controller defaults and legacy stick migration passed");
}
