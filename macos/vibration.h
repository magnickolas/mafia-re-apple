#pragma once
// The game's force feedback as vibration (vibration.cpp). No Windows headers.
class C_FF_effect;
namespace mafia {
extern bool vibration;           // on unless --no-vibration or the iOS Settings app's Vibration says otherwise
C_FF_effect *newVibration();     // an effect for C_ff_manager, played by the motors instead of a joystick
void vibrationLevels(float &low, float &high);  // what the playing effects add up to now, 0..1 for each motor
}
