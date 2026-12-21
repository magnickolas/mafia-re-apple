#pragma once
#include <scancodes.h>
struct IDirectInput7A;
#include <windows.h>
struct DIMOUSESTATE { LONG lX, lY, lZ; BYTE rgbButtons[4]; };
