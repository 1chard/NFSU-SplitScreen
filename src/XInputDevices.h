#pragma once
#include <cstdint>
#include <cstddef>
#include <windows.h>
#include <xinput.h>

using PadLog = void (*)(const char*, ...);
// Installs the U1 gamepad adapter on the verified DirectInput8Create import.
bool InstallXInputDevices(uintptr_t importSlot, bool nativeSony, PadLog log);

// Reads the same seat as the corresponding DirectInput device.
bool ReadSplitPad(int seat, XINPUT_STATE* out);
void SetRaceRumble(int localPlayers, const XINPUT_VIBRATION (&motors)[2]);
// Used when building the controller configuration tabs. Includes idle devices.
bool GetSplitPadName(int slot, char* name, size_t capacity);

// Supplies a synthetic physical pad to the integration test. Indices 0..5.
void XPadSetVirtual(int index, bool connected, uint16_t buttons, uint8_t lt, uint8_t rt,
                    int16_t lx, int16_t ly, int16_t rx, int16_t ry);
