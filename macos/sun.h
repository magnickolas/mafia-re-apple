#pragma once
// --sun-rays: beams of sunlight past what stands before the sun, and small shadows traced towards it, both through the
// finished picture's depth (sun.metal)
class I3D_scene;

extern bool g_sunRays;

namespace mafia {
void sunRays(I3D_scene *);      // after the scene, before what is drawn over it
}
