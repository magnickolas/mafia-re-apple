#pragma once
#include <vector>
// --sun-rays: beams of sunlight past what stands before the sun, and the shadows of what doesn't move, as the
// buildings, through a map drawn from the sun's side now and then (sun.metal). Vehicles and people have the
// game's own, laid on together with these: where two meet it's no darker.
class I3D_scene;
class I3D_frame;
class I3D_sector;
struct IDirect3DTexture8;

extern bool g_sunRays;

namespace mafia {
struct SunMap {
    static constexpr float reach = 128, deep = 200;     // metres from the middle: to the sides, and along the light
    float middle[3], across[3], down[3], towards[3];
    struct Vertex { float pos[3], uv[2]; };
    struct Part { IDirect3DTexture8 *texture; std::vector<Vertex> vertices; };
    std::vector<Part> parts;    // the first has no texture: all of it casts
    bool fresh = false;         // to be drawn
    bool on = false;
};
// How far indoors a visual is, lit by that sector: 1 in a room or tunnel, with some time to change for what moves.
// 2 more for people's and vehicles'.
float indoors(I3D_frame *, I3D_sector *);
bool isAlive(I3D_frame *);  // a person's or vehicle's, by the last picture
bool sunShining();          // sunRays are to lay the game's own shadows on, one with the buildings'
void sunCasterTurned(I3D_frame *);   // a bridge's leaf, which moves without being a model: the map has to keep up with it
void sunRays(I3D_scene *);      // after the scene, before what is drawn over it
}
