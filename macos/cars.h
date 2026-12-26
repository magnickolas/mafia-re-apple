#pragma once
// --car-reflections: the vehicles' paint and chrome reflect the map's sky, by the pixel (cars.metal)
class I3D_frame;

extern bool g_carReflections;

namespace mafia {
// How much of the sky over the vehicle that this is a part of is open, 0 under a roof to 1; changes smoothly
float openSky(I3D_frame *part);
bool isCar(I3D_frame *part);    // whether this is a part of a vehicle that openSky was asked about a moment ago
extern float carSky;    // openSky's, for the next draw with D3DRS_CAR set
}
