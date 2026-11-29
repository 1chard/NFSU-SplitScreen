#pragma once
#include "XInputDevices.h"

bool InstallSplitGarage(PadLog log);
bool SplitGarageHasPreviews();
void SplitGarageRenderSeat(int seat); // 0/1 for a pass, -1 to restore the engine's view IDs
