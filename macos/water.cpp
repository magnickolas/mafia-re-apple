#include "water.h"
#include "I3D/I3D.h"
#include "I3D/I3d_internal.h"
#include "IGraph/IGraph.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <vector>

extern int driverTickTime;
bool g_waterEffects = false;

namespace mafia {
WaterSky waterSky;

// "name", or "nameNN.bmp" for the frames of an animated one
static bool named(const char *file, const char *name, bool frames) {
    const size_t n = strlen(name);
    if (strncasecmp(file, name, n)) return false;
    file += n;
    if (frames && !(isdigit(uint8_t(*file++)) && isdigit(uint8_t(*file++)))) return false;
    return !*file || *file == '.';
}
// All the open water in the game's maps. 0HVODA, whose name says water, is the tin on water tanks, and 2LVOD the foam
// around a ship.
bool isWater(const ITexture *t) {
    const char *file = t ? t->m_pName : nullptr;
    if (!file || !strchr("02Tt", *file)) return false;
    return named(file, "00TEST", true)      // the city's rivers, and most of the countryside's
        || named(file, "2V", true)          // the countryside
        || named(file, "2W", true)          // streams and channels
        || named(file, "2VLNY", true)       // the harbour's waves
        || named(file, "2SEA", true)
        || named(file, "TVODA", false) || named(file, "TVODA1", false);
}

namespace {
struct SkyFace {
    S_vector a, ab, ac;
    I3D_text_coor ta, tb, tc;
    IDirect3DTexture8 *texture;
    S_vector light;
};
struct Sky {
    std::vector<I3D_visual *> parts;  // the opaque, textured ones
    I3D_visual *sun = nullptr;
};
void collect(I3D_frame *frame, Sky &sky) {
    for (; frame; frame = frame->m_pNext) {
        if (!frame->IsOn()) continue;
        auto *v = static_cast<I3D_visual *>(frame);
        if (frame->GetType() == FRAME_VISUAL && v->vis_flags & VISF_OBJECT && static_cast<I3D_object *>(v)->GetMesh()) {
            auto *level = static_cast<I3D_object *>(v)->GetMesh()->GetLOD(0);
            auto *mat = level && level->fgroups ? level->fgroups->material : nullptr;
            if (mat && mat->texture) {
                if (mat->texture->m_pName && !strncasecmp(mat->texture->m_pName, "2SUN", 4)) sky.sun = v;
                else if (!(mat->flags & (MATF_TXT_ALPHA | MATF_CKEY_ALPHA | MATF_ADD_MODE))) sky.parts.push_back(v);
            }
        }
        collect(frame->m_pChild, sky);
    }
}
uint64_t mix(uint64_t hash, const void *data, size_t size) {
    for (auto *p = static_cast<const uint8_t *>(data); size--; ++p) hash = (hash ^ *p) * 1099511628211u;
    return hash;
}
// The texture around (u, v), averaged over an eighth of its size
S_vector average(IDirect3DTexture8 *t, float u, float v) {
    const auto &s = *t->levels[0];
    const int w = s.desc.Width, h = s.desc.Height, n = 4;
    float sum[3] = {};
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            // Clamped: the sky's pictures end at its box's edges
            const int x = int((std::clamp(u, 0.f, 1.f) + ((i + .5f) / n - .5f) / 8) * w);
            const int y = int((std::clamp(v, 0.f, 1.f) + ((j + .5f) / n - .5f) / 8) * h);
            const uint32_t c = texel(s, size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1));
            for (int k = 0; k < 3; ++k) sum[k] += c >> (16 - 8*k) & 255;
        }
    const float scale = 1.f / (n * n * 255);
    return S_vector(sum[0] * scale, sum[1] * scale, sum[2] * scale);
}
// The backdrop's box seen from its middle, in every direction above the horizon
void paint(const Sky &sky, const S_vector &ambient, const S_vector &fallback) {
    std::vector<SkyFace> faces;
    for (auto *v : sky.parts) {
        auto *level = static_cast<I3D_object *>(v)->GetMesh()->GetLOD(0);
        const S_matrix &m = v->GetGeoMatrix();
        const I3D_vertex *vertices = level->LockVertices(0);
        for (auto *fg = level->fgroups; fg; fg = fg->next) {
            if (!fg->material || !fg->material->texture || !fg->material->texture->m_pD3DTexture8) continue;
            const I3D_triface *t = fg->GetFaces();
            for (int i = 0; i < fg->num_faces; ++i) {
                const I3D_vertex &a = vertices[t[i].vi[0]], &b = vertices[t[i].vi[1]], &c = vertices[t[i].vi[2]];
                const S_vector pa = a.pos * m, pb = b.pos * m, pc = c.pos * m;
                faces.push_back({pa, pb - pa, pc - pa, a.tex, b.tex, c.tex, fg->material->texture->m_pD3DTexture8,
                                 ambient + fg->material->emissive});
            }
            fg->UnlockFaces();
        }
        level->UnlockVertices();
    }
    for (int y = 0; y < WaterSky::height; ++y)
        for (int x = 0; x < WaterSky::width; ++x) {
            const float step = (y + .5f) / WaterSky::height, up = step * step, flat = std::sqrt(1 - up*up);
            const float turn = (x + .5f) / WaterSky::width * 2 * float(M_PI);
            const S_vector dir(std::sin(turn) * flat, up, std::cos(turn) * flat);
            S_vector color = fallback;
            float nearest = 1e30f;
            for (const auto &f : faces) {
                const S_vector p = dir.Cross(f.ac);
                const float det = f.ab.Dot(p);
                if (std::fabs(det) < 1e-9f) continue;
                const S_vector from = -f.a, q = from.Cross(f.ab);
                const float s = from.Dot(p) / det, t = dir.Dot(q) / det, distance = f.ac.Dot(q) / det;
                if (s < -1e-4f || t < -1e-4f || s + t > 1.0001f || distance <= 0 || distance >= nearest) continue;
                nearest = distance;
                const float r = 1 - s - t;
                color = average(f.texture, f.ta.u*r + f.tb.u*s + f.tc.u*t, f.ta.v*r + f.tb.v*s + f.tc.v*t);
                color.x *= f.light.x;
                color.y *= f.light.y;
                color.z *= f.light.z;
            }
            auto byte = [](float c) { return uint32_t(std::clamp(c, 0.f, 1.f) * 255 + .5f); };
            waterSky.pixels[y * WaterSky::width + x] = 0xff000000 | byte(color.x) << 16 | byte(color.y) << 8 | byte(color.z);
        }
    ++waterSky.version;
}
}

void updateWater(I3D_scene *scene) {
    static uint number;
    static I3D_scene *last;
    if (number == RenderNumber && last == scene) return;
    number = RenderNumber;
    last = scene;
    waterSky.seconds = driverTickTime % (waterPeriod * 1000) / 1000.f;
    static Sky sky;
    sky.parts.clear();
    sky.sun = nullptr;
    collect(scene->backdrop_sector->m_pChild, sky);

    S_vector ambient(0.0f, 0.0f, 0.0f), fallback = scene->bg_color;
    for (int i = 0; i < scene->backdrop_sector->lights.size(); ++i) {
        const I3D_light *l = scene->backdrop_sector->lights[i];
        if (l->ltype == I3DLIGHT_AMBIENT && l->IsOn()) ambient += l->GetColor();
    }
    if (const I3D_light *fog = scene->primary_sector->fog_light) fallback = fog->GetDiffuse();
    // The box doesn't move and seldom changes: its colours are worked out again only then
    uint64_t hash = mix(1469598103934665603u, &ambient, sizeof(ambient));
    hash = mix(hash, &fallback, sizeof(fallback));
    for (auto *v : sky.parts) {
        const auto *level = static_cast<I3D_object *>(v)->GetMesh()->GetLOD(0);
        hash = mix(hash, &v->GetGeoMatrix(), sizeof(S_matrix));
        for (const auto *fg = level->fgroups; fg; fg = fg->next) {
            const ITexture *t = fg->material ? fg->material->texture : nullptr;
            const uint64_t key[] = {uint64_t(fg), uint64_t(t), t ? uint64_t(t->m_pD3DTexture8) : 0};
            hash = mix(hash, key, sizeof(key));
        }
    }
    static uint64_t painted;
    if (hash != painted || !waterSky.version) paint(sky, ambient, fallback);
    painted = hash;

    // The strongest light from above is the sun or the moon. The sun in the picture, where there is one, says better
    // where it is.
    S_vector direction(0.0f, 1.0f, 0.0f), color(0.0f, 0.0f, 0.0f);
    float strongest = 0, casting = 0;
    S_vector light(0.0f, 1.0f, 0.0f);
    for (int i = 0; i < scene->primary_sector->lights.size(); ++i) {
        I3D_light *l = scene->primary_sector->lights[i];
        if (l->ltype != I3DLIGHT_DIRECTIONAL || !l->IsOn()) continue;
        const S_vector down = l->GetWorldDir(), c = l->GetColor();
        const float strength = c.x + c.y + c.z;
        if (down.y > -.1f) continue;
        const float casts = l->CastsShadows() ? strength : strength * .001f;
        if (casts > casting) {
            casting = casts;
            light = -down;
        }
        if (strength <= strongest) continue;
        strongest = strength;
        direction = -down;
        color = c;
    }
    if (casting) light.Normalize();
    else light = S_vector(0.0f, 0.0f, 0.0f);
    memcpy(waterSky.light, &light, sizeof(waterSky.light));
    if (sky.sun) {
        direction = sky.sun->GetWBoundVolume().bsphere.pos;
        const S_vector warm(1.0f, .9f, .72f);
        color = warm * std::max(strongest / 3, .5f);
    }
    direction.Normalize();
    memcpy(waterSky.sun, &direction, sizeof(waterSky.sun));
    memcpy(waterSky.sunColor, &color, sizeof(waterSky.sunColor));
}
}
