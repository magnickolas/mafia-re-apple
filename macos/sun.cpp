#include "sun.h"
#include "water.h"
#include "I3D/I3D.h"
#include "I3D/I3d_internal.h"
#include "IGraph/IGraph.h"
#include <algorithm>
#include <cmath>

extern int driverTickTime;
bool g_sunRays = false;

namespace mafia {
void sunRays(I3D_scene *scene) {
    const I3D_camera *camera = scene->current_camera;
    if (!g_sunRays || !camera || camera->orthogonal) return;
    updateWater(scene);

    // Rooms and tunnels are sectors of their own
    static I3D_scene *last;
    static float outside;
    static int time;
    const float target = camera->sector == scene->primary_sector ? 1 : 0;
    const int passed = driverTickTime - time;
    if (last != scene || passed < 0 || passed > 2000) outside = target;
    else outside += (target - outside) * (1 - std::exp(-passed / 300.0f));     // milliseconds
    last = scene;
    time = driverTickTime;

    // How bright the sky around the sun is: dark clouds and the night leave neither beams nor shadows
    const float *sun = waterSky.sun, *color = waterSky.sunColor;
    const float turn = std::atan2(sun[0], sun[2]) / (2 * float(M_PI));
    const int x = int((turn - std::floor(turn)) * WaterSky::width) % WaterSky::width;
    const int y = std::min(int(std::sqrt(std::max(sun[1], 0.f)) * WaterSky::height), WaterSky::height - 1);
    const uint32_t c = waterSky.pixels[y * WaterSky::width + x];
    const float bright = (.299f * (c >> 16 & 255) + .587f * (c >> 8 & 255) + .114f * (c & 255)) / 255;
    const float t = std::clamp((bright - .32f) / .28f, 0.f, 1.f);
    const float strength = outside * t * t * (3 - 2*t) * std::min(color[0] + color[1] + color[2], 1.f);
    if (sun[1] > .02f && strength > .01f) m_pD3DDevice8->SunRays(sun, waterSky.light, color, strength);
}
}
