#pragma once
#include "XInputDevices.h"

bool InstallControlTabs(PadLog log);
// Resolve the game's DirectInput index to our virtual seat, or -1 for another device.
int VirtualPadSlot(int index);
