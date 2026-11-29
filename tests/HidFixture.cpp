// Exercise the pinned backend's real USB/BT decoder without starting HID I/O.
#include <initializer_list>
#include "SonyDisplayName.cpp"

bool TestSonyReports() {
    Slot slot = {};
    InitializeCriticalSection(&slot.cs);
    bool passed = true;
    InitializeSonyLights();
    InitializeCriticalSection(&g_slot[0].cs);
    g_slot[0].wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    for (bool ds4 : {false, true}) {
        for (bool usb : {true, false}) {
            slot.ds4 = ds4;
            slot.usb = usb;
            slot.outLen = usb ? 64 : 78;
            DsOutput motors = g_slot[0].want;
            motors.largeMotor = 193;
            motors.smallMotor = 100;
            uint8_t output[78]{};
            BuildReport(&slot, motors, false, output, 0);
            const int motorOffset = ds4 ? (usb ? 4 : 6) : (usb ? 3 : 5);
            passed &= output[motorOffset] == (ds4 ? 100 : 50) &&
                      output[motorOffset + 1] == 193;
            const int blueOffset = ds4 ? motorOffset + 4 : (usb ? 47 : 49);
            passed &= output[blueOffset] == 64;
            SetSonyPlayerLights(0, 0);
            passed &= g_slot[0].want.playerLeds == 0x04 && g_slot[0].want.rgb[2] == 64;
            SetSonyPlayerLights(0, 1);
            SetSonyMotors(0, 193, 100);
            BuildReport(&slot, g_slot[0].want, false, output, 0);
            passed &= output[blueOffset - 2] == 96 && output[blueOffset - 1] == 48 &&
                      output[blueOffset] == 0 && output[motorOffset + 1] == 193;
            if (!ds4) passed &= output[blueOffset - 3] == 0x2A;
            SetSonyPlayerLights(0, -1);
            slot.have = false;
            uint8_t report[78] = {};
            report[0] = usb ? 0x01 : ds4 ? 0x11 : 0x31;
            uint8_t* data = report + (usb ? 0 : ds4 ? 2 : 1);
            data[1] = 0;
            data[2] = 255;
            data[3] = 255;
            data[4] = 128;
            int face = ds4 ? 5 : 8;
            data[face] = 0x21; // Cross + north-east
            data[face + 1] = 0x20; // Options
            data[ds4 ? 8 : 5] = 127;
            data[ds4 ? 9 : 6] = 255;
            ParseInput(&slot, report, usb ? 64 : 78);
            passed &= slot.have && slot.st.buttons == (XB_A | XB_START | XB_DPAD_UP | XB_DPAD_RIGHT) &&
                      slot.st.leftTrigger == 127 && slot.st.rightTrigger == 255 &&
                      slot.st.thumbLX == -32767 && slot.st.thumbLY < -32000 && slot.st.thumbRX > 32000 &&
                      slot.st.thumbRY == 0;
            if (!usb) {
                auto packet = slot.st.packet;
                report[0] = 0x01;
                ParseInput(&slot, report, 10);
                passed &= slot.st.packet == packet;
            }
        }
    }
    DeleteCriticalSection(&slot.cs);
    CloseHandle(g_slot[0].wake);
    DeleteCriticalSection(&g_slot[0].cs);
    return passed;
}
