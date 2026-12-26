#pragma once
// --water: what the water's surfaces are, and the sky and the sun over them (water.cpp). device.cpp hands them to the
// shaders in water.metal, and for --car-reflections to the one in cars.metal.
#include <cstddef>
#include <cstdint>

class ITexture;
class I3D_scene;
struct IDirect3DSurface8;

extern bool g_waterEffects;

namespace mafia {
struct WaterSky {
    static constexpr int width = 32, height = 8;
    // ARGB by direction: clockwise from north across, and down the rows from the horizon to the zenith, at the squares
    // of equal steps of the height
    uint32_t pixels[width * height];
    unsigned version = 0;           // counts the changes of pixels
    float sun[3];                   // towards the sun, the moon or what else lights the scene
    float sunColor[3];
    float light[3];                 // towards the light that casts the shadows, which can be another way than the sun
    float seconds;                  // of the game's time, which stands still while it is paused
};
extern WaterSky waterSky;
constexpr int waterPeriod = 1000;   // seconds, after which the ripples repeat (water.metal)

bool isWater(const ITexture *);     // by the texture's name, which a mod's replacement keeps
void updateWater(I3D_scene *);      // before the frame's first water or vehicle; again does nothing
uint32_t texel(const IDirect3DSurface8 &, size_t index);  // as ARGB (device.cpp)
}
