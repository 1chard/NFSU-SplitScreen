#pragma once

namespace ControllerPreset {
enum Action : int {
    None, Throttle, Brake, SteerLeft, SteerRight, Handbrake, Nitrous,
    ShiftUp, ShiftDown, LookBack, ChangeCamera, Pause = 12, ResetCar = 14
};

// The first sixteen entries are buttons. The last sixteen are four POVs
// with four directions each. The separate menu bindings begin at 0x98.
enum Button { A, B, X, Y, LeftBumper, RightBumper, Back, Start, LeftClick, RightClick, LeftTrigger, RightTrigger };
constexpr int povLeft = 18, povRight = 19;
constexpr int leftStickX = 0, rightStickY = 16, triggerRightAxis = 24, triggerLeftAxis = 28;
constexpr int axisOffset = 0x244, axisSign = 0x254, axisEnabled = 0x264;
constexpr int steering = 0, gas = 1, brake = 2, combined = 3;

inline int* Bindings(void* record) { return reinterpret_cast<int*>(static_cast<unsigned char*>(record) + 0x18); }
inline int* Axes(void* record) { return reinterpret_cast<int*>(static_cast<unsigned char*>(record) + axisOffset); }
inline int* Signs(void* record) { return reinterpret_cast<int*>(static_cast<unsigned char*>(record) + axisSign); }
inline unsigned char* Enabled(void* record) { return static_cast<unsigned char*>(record) + axisEnabled; }

}

inline void ApplyControllerPreset(void* record, int preset) {
    using namespace ControllerPreset;
    if (preset < 1 || preset > 3) return;
    auto* buttons = Bindings(record);
    for (int i = 0; i < 32; ++i) buttons[i] = None;
    buttons[povLeft] = SteerLeft;
    buttons[povRight] = SteerRight;
    buttons[Back] = ResetCar;
    buttons[Start] = Pause;

    auto* axes = Axes(record);
    auto* signs = Signs(record);
    auto* enabled = Enabled(record);
    axes[steering] = leftStickX;
    axes[gas] = triggerRightAxis;
    axes[brake] = triggerLeftAxis;
    axes[combined] = rightStickY;
    signs[steering] = 1;
    signs[gas] = signs[brake] = 1;
    signs[combined] = 1;
    enabled[steering] = 1;
    enabled[gas] = enabled[brake] = preset != 1;
    enabled[combined] = enabled[combined + 1] = 0;

    switch (preset) {
    case 1: // PS2 Type 1
        buttons[A] = Throttle;
        buttons[X] = Brake;
        buttons[Y] = ChangeCamera;
        buttons[B] = LookBack;
        buttons[LeftBumper] = Nitrous;
        buttons[RightBumper] = Handbrake;
        buttons[LeftTrigger] = ShiftDown;
        buttons[RightTrigger] = ShiftUp;
        break;
    case 2: // Xbox Type 1 (White -> LB, Black -> RB)
        buttons[A] = Handbrake;
        buttons[B] = Nitrous;
        buttons[X] = ShiftUp;
        buttons[Y] = ShiftDown;
        buttons[LeftBumper] = ChangeCamera;
        buttons[RightBumper] = LookBack;
        break;
    case 3: // PS2 Type 3
        buttons[A] = Nitrous;
        buttons[X] = Handbrake;
        buttons[Y] = ChangeCamera;
        buttons[B] = LookBack;
        buttons[LeftBumper] = ShiftDown;
        buttons[RightBumper] = ShiftUp;
        break;
    }
}

// Only the old PS2 Type 1 preset stored an out-of-range gas sign (2)
// with its native combined right-stick axis. Manual axis binds use +/-1.
inline void RemoveLegacyPresetStickPedals(void* record) {
    using namespace ControllerPreset;
    auto* signs = Signs(record);
    auto* enabled = Enabled(record);
    if (signs[gas] == 2 && !enabled[gas] && signs[combined] == 1 &&
        Axes(record)[combined] == rightStickY) {
        enabled[combined] = enabled[combined + 1] = 0;
        signs[gas] = 1;
    }
}
