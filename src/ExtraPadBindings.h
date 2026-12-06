#pragma once
#include "XInputDevices.h"

void InitExtraPadBindings(const wchar_t* modIni, int preset, PadLog log);
// Only the editable tables and analog setup are transferred. The caller owns
// the 0x270-byte native record and its device index, object pointers and state.
void LoadPadBindings(int slot, void* record);
bool SavePadBindings(int slot, const void* record);
void CopyPhysicalPadBindings(int slot, void* record);
void PollPhysicalPadRecord(void* record);
