#pragma once

#include "Main.h"

#include "I3D/I3d_math.h"

class C_roads;

// The port's: --gps-radar or the iOS Settings app's switch, a map of the streets with the way to the compass's
// destination in place of the radar
extern bool g_gpsRadar;

// The streets come from the traffic's road network, and so does the way. DrawAll draws the radar's cars between them.
namespace gps_radar
{
// How the radar's part of DrawAll places the world: turned and moved by matrix, then scaled around centre
struct View
{
    S_matrix matrix;
    S_vector2 centre;
    float radius;       // of the round map, in pixels
    float scale;        // pixels in a metre
    float unit;         // pixels in one of the 800x600 screen's
};

// Forgets the streets and the way: the mission closes
void Reset();
void Tick(uint time);
// How many metres the map shows from its centre to its rim, more at speed
float Range();
// Finds the way from a position to another, or none without roads (roads or to NULL) or too far from any
void Update(C_roads *roads, const S_vector &from, const S_vector *to, float speed);
// The metres left, negative without a way
float Distance();

// The round dark ground, and what hides the rest of the square around it: before the viewport is set to the square, with
// ZFUNC_ALWAYS
void DrawGround(const View &view);
// The streets and the way on them, under the cars
void DrawStreets(const View &view);
// The player's arrow, the destination's marker (NULL for none), at the rim if it is farther, and the rim
void DrawMarks(const View &view, const S_vector &player, const S_vector &dir, const S_vector *to);
}
