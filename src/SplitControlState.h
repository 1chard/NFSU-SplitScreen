#pragma once
#include <cstdint>
#include <cstring>

struct ControlState {
    uint32_t buttons = UINT32_MAX, extraButtons = UINT32_MAX;
    uint8_t gas = 0, brake = 0, steer = 128, vertical = 128;
    uint32_t reserved = 0;
};
static_assert(sizeof(ControlState) == 16);

// The keyboard's buttons are already mapped by the game, including digital
// steering and pedals. The four analog bytes belong to the gamepad.
inline void MergeKeys(ControlState& pad, const ControlState& keys) {
    pad.buttons &= keys.buttons;
    pad.extraButtons &= keys.extraButtons;
}

// Each PC device record contains its own profile-mapped state. Keyboard and
// joystick indices may overlap, so inspect the device type before the index.
template<size_t N>
inline void ReadControlRecords(const uint8_t* records, int keyboardSeat, ControlState (&out)[N]) {
    ControlState keys;
    for (int i = 0; i < 6; ++i) {
        const auto record = records + i*0x270;
        int index, type;
        std::memcpy(&index, record+0x130, sizeof(index));
        std::memcpy(&type, record+0x134, sizeof(type));
        if (index < 0) continue;
        ControlState mapped;
        std::memcpy(&mapped, record+8, 12);
        if (type == 0x13) MergeKeys(keys, mapped);
        else if (index < 2 && type >= 0x14 && type <= 0x16)
            out[index] = mapped;
    }
    if (static_cast<size_t>(keyboardSeat) < N) MergeKeys(out[keyboardSeat], keys);
}

// A held remapped button must not become a new menu press when the native
// scanner changes contexts, or pause the game again on return to the race.
struct SplitPauseInput {
    int owner = -1;
    int requestedBy = -1;
    uint32_t held[4][2]{};

    bool AcceptRequest(int port) {
        if (port < 0 || port >= 4 || (owner >= 0 && port != owner) || requestedBy >= 0) return false;
        requestedBy = port;
        return true;
    }

    template<size_t N>
    void Sample(int nextOwner, ControlState (&seats)[N]) {
        static_assert(N <= 4);
        requestedBy = -1;
        for (size_t i = 0; i < N; ++i) {
            auto& state = seats[i];
            if (owner != nextOwner) {
                held[i][0] = ~state.buttons;
                held[i][1] = ~state.extraButtons;
            } else {
                held[i][0] &= ~state.buttons;
                held[i][1] &= ~state.extraButtons;
            }
            state.buttons |= held[i][0];
            state.extraButtons |= held[i][1];
            if (nextOwner >= 0 && i != nextOwner) state = {};
        }
        owner = nextOwner;
    }
};
