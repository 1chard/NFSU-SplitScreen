#pragma once
#include "XInputDevices.h"

bool InstallFourPlayerGarage(PadLog log);
extern "C" bool FourPlayersRequested();
extern "C" const void* FourPlayerRide(int seat);
extern "C" int FourPlayerTransmission(int seat);
