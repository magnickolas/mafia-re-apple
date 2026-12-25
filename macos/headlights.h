#pragma once
// Unless --no-steady-headlights: the player's headlights light the ground and the buildings by the pixel. The original lights them
// by the vertex, and a piece of road has them so far apart that its light comes and goes as the car passes them.
extern bool g_steadyHeadlights;    // ls3df/I3D/render/T_l.cpp

namespace mafia {
// Mirrored by fixed.metal. In the space of what is drawn; device.cpp makes pos relative to the eye.
struct Spot {
    float pos[3], near;
    float dir[3], far;             // towards the light
    float color[3], fade;          // 1 / (far - near)
    float outer, inner, cone, on;  // the cosines of the cone's angles, and 1 / (inner - outer)
};
struct Spots {
    static constexpr int most = 4;
    Spot spots[most];              // on is 0 from the first unused one
};
// For the next draw, with D3DRS_SPOTS set
extern Spots spots;
extern const float *spotNormals;   // three floats per vertex
}
