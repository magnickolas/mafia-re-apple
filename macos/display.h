#pragma once
#include <cstdint>
#include "headlights.h"

struct SDL_Window;
namespace metal {
// Packed scalars mirrored by Uniforms in fixed.metal. The original D3D
// row-vector matrices become column-vector matrices when read by Metal.
struct Stage {
    uint32_t color, first, second, alpha, alphaFirst, alphaSecond, uv;
    float bias;
};
struct Uniforms {
    float transform[16];  // of the vertices relative to the eye (device.cpp's eyeTransform)
    float eye[4];           // w: what is solid leaves in the frame's alpha (--sun-rays)
    float viewport[4];
    uint32_t stride, first, screen, color, specular, uv, pairs, factor;
    Stage stage[2];
    uint32_t alphaTest, alphaRef, fog, fogColor;
    float fogStart, fogEnd, density, depthOffset;
};
static_assert(sizeof(Uniforms) == 224);
struct Water {  // water.metal's and cars.metal's
    float axes[3][4];
    float eye[4];
    float sun[4];
    float sunColor[4];  // w: how open the sky over a car is
};

struct Sun {  // sun.metal's
    float viewport[4];
    float scale[2], depth[2];
    float sun[4];
    float light[4];
    float color[4];
    float toMap[3][4];      // from the view to the shadows' map: across, down and towards the sun
    float mapped[4];        // how much the map counts; a texel's size, its depth and width, in metres
};
struct SunVertex { float pos[3], uv[2]; };  // pos in the map: -1 to 1, -1 to 1, 0 to 1
struct SunPart { void *texture; unsigned first, count; };  // with a texture, only what isn't transparent

constexpr unsigned SunShade = 12;   // as srcBlend: only notes the shadow in the alpha
struct State {
    Uniforms uniforms;
    void *textures[2];
    unsigned samplers[2];
    unsigned srcBlend, dstBlend, depthTest, cull;
    int bias;
    float layer;  // 0 to 16, which of two surfaces in the same place shows: the higher
    bool depthWrite, wireframe;
    float zmin, zmax;
    const Water *water;  // drawn as moving water, with the sky over it; or null
    void *sky;
    const mafia::Spots *spots;  // lights it by the pixel; or null
    bool car;                   // drawn as a vehicle's paint, with water and spots for it
    const float *normals;       // with spots: three floats for each of the vertices
};
enum Primitive { Points, Lines, LineStrip, Triangles, TriangleStrip };

bool start(SDL_Window *, int width, int height, bool vsync, bool stats, int samples);
void stop();
void resize(int width, int height);  // between frames
int width();
int height();
void clear(bool color, uint32_t argb, bool depth, float z);
void draw(const State &, Primitive, const void *vertices, unsigned vertexCount,
          const uint16_t *indices, unsigned count);
void sunRays(const Sun &);
int sunMapSize();
void sunMap(const SunVertex *, unsigned count, const SunPart *, unsigned parts);  // before sunRays, which keep it
void *texture(int width, int height, int levels);
void upload(void *, int level, int width, int height, const void *bgra);
void release(void *);
void gamma(const uint16_t *r, const uint16_t *g, const uint16_t *b);
void present();
void readback(void *bgra);
void readDepth(uint16_t *);
bool capture(const char *path);
}
