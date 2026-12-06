#pragma once
#include "XInputDevices.h"

bool InstallFourPlayersRace(PadLog log);
extern "C" bool FourPlayersActive();
extern "C" void* FourPlayerAt(int seat);
extern "C" int FourPlayerCreatingSeat();
