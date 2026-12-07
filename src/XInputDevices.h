#pragma once
#include <cstdint>
#include <cstddef>
#include <windows.h>
#include <xinput.h>

using PadLog = void (*)(const char*, ...);
// Installs the U1 gamepad adapter on the verified DirectInput8Create import.
bool InstallXInputDevices(uintptr_t importSlot, bool nativeSony, PadLog log);

// Seats 0/1 also feed the two native DirectInput devices. Seats 2/3 feed
// the four-player garage and race through the same physical assignment.
void BeginSplitJoin();
void EndSplitJoin();
void EnableSplitTrackInput();
int PollSplitJoin(int seat, bool focused);
int SplitKeyboardSeat();
bool ReadSplitPad(int seat, XINPUT_STATE* out);
struct IDirectInputDevice8A;
struct DIJOYSTATE2;
bool ConvertSplitPad(IDirectInputDevice8A* model, const XINPUT_STATE& pad, DIJOYSTATE2& result);
void SetRaceRumble(int localPlayers, const XINPUT_VIBRATION (&motors)[4]);
// Used when building the controller configuration tabs. Includes idle devices.
constexpr int kSplitPadPositions = 5;
unsigned SplitPositionRevision();
int SplitSeatPadSlot(int seat);
int SoloSplitPadSlot();
bool ReadPhysicalSplitPad(int slot, XINPUT_STATE* out);
// Extra setup tabs borrow the second native joystick for button/axis capture.
void SetSplitBindingCapture(int physicalSlot);
bool GetSplitPadName(int slot, char* name, size_t capacity);

// Supplies a synthetic physical pad to the integration test. Indices 0..5.
void XPadSetVirtual(int index, bool connected, uint16_t buttons, uint8_t lt, uint8_t rt,
                    int16_t lx, int16_t ly, int16_t rx, int16_t ry);
