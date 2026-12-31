#include "sun.h"
#include "water.h"
#include "I3D/I3D.h"
#include "I3D/I3d_internal.h"
#include "IGraph/IGraph.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

extern int driverTickTime;
bool g_sunRays = false;

namespace mafia {
namespace {
SunMap map;
bool turning;       // sunCasterTurned since the map was drawn
float shining;      // how strong the sun was in the last picture, 0 without --sun-rays

// What moves has the game's own shadows: people, who have joints, vehicles, which have wheels,
// and what isn't where it was when the map was drawn last.
bool alive(I3D_frame *frame) {
    for (; frame; frame = frame->m_pNext) {
        const char *name = frame->GetName();
        if (frame->GetType() == FRAME_JOINT || (name && (strstr(name, "WHL") || strstr(name, "WHEEL"))) ||
            alive(frame->m_pChild)) return true;
    }
    return false;
}
bool moves(I3D_frame *root) {
    static std::unordered_map<I3D_frame *, S_vector> places;
    if (root->GetType() != FRAME_MODEL) return false;
    if (alive(root->m_pChild)) return true;
    if (places.size() > 20000) places.clear();
    const S_vector pos = root->GetWorldPos();
    auto [place, added] = places.try_emplace(root, pos);
    const bool moved = (pos - place->second).Magnitude2() > 1e-4f;
    place->second = pos;
    return moved;
}
void add(I3D_object *object) {
    if (object->transparency < .9f || object->fade < .9f) return;
    I3D_mesh_level *level = object->GetMesh()->GetLOD(0);
    if (!level) return;
    const I3D_bsphere &around = object->GetWBoundVolume().bsphere;
    const S_vector middle(map.middle[0], map.middle[1], map.middle[2]);
    const S_vector across(map.across[0], map.across[1], map.across[2]), down(map.down[0], map.down[1], map.down[2]);
    const S_vector towards(map.towards[0], map.towards[1], map.towards[2]);
    const S_vector to = around.pos - middle;
    if (std::fabs(to.Dot(across)) > map.reach + around.radius || std::fabs(to.Dot(down)) > map.reach + around.radius) return;

    S_matrix m = object->GetGeoMatrix();
    // A tree is a few pictures through its middle, as wide as it is deep. They cast from its far side, or they would
    // shade each other, and turned by a third and two thirds of a right angle too, or its shadow would be a star.
    const bool billboard = object->GetVisualType() == I3D_VISUAL_BILLBOARD;
    const I3D_bbox &box = object->GetWBoundVolume().bbox;
    const S_vector size = box.max - box.min, axis = (box.min + box.max) * .5f;
    const bool tree = size.y > 2.5f && (billboard || std::max(size.x, size.z) < 1.6f * std::min(size.x, size.z));
    if (billboard) {
        S_vector sun = around.pos + towards * 1000.0f;      // turned to it, as they turn to the eye
        static_cast<I3D_billboard *>(object)->ProductBillMatrix(sun, &m);
    }
    const I3D_vertex *vertices = level->LockVertices(I3DMESHLOCK_READONLY);
    for (I3D_face_group *fg = level->fgroups; fg; fg = fg->next) {
        I3D_material *material = fg->material;
        if (!material || material->flags & MATF_ADD_MODE || material->alpha < .9f) continue;
        IDirect3DTexture8 *texture = nullptr;
        if (material->flags & (MATF_TXT_ALPHA | MATF_CKEY_ALPHA) && material->GetTexture())
            texture = material->GetTexture()->m_pD3DTexture8;
        auto part = std::find_if(map.parts.begin(), map.parts.end(), [&](auto &p) { return p.texture == texture; });
        if (part == map.parts.end()) part = map.parts.insert(part, {texture, {}});
        const bool leaves = tree && texture;
        const float back = leaves ? std::min(around.radius * .8f, 4.0f) : 0;
        const I3D_triface *t = fg->GetFaces();
        for (int turn = 0; turn < (leaves && !billboard ? 3 : 1); ++turn) {
            const float c = std::cos(turn * float(M_PI) / 6), s = std::sin(turn * float(M_PI) / 6);
            for (int i = 0; i < fg->num_faces; ++i)
                for (int k = 0; k < 3; ++k) {
                    const I3D_vertex &v = vertices[t[i].vi[k]];
                    S_vector p = v.pos * m - axis;
                    p = S_vector(p.x * c + p.z * s, p.y, p.z * c - p.x * s) + axis - middle;
                    part->vertices.push_back({{p.Dot(across), p.Dot(down), p.Dot(towards) - back}, {v.tex.u, v.tex.v}});
                }
        }
        fg->UnlockFaces();
    }
    level->UnlockVertices();
}
void collect(I3D_frame *frame, bool top) {
    for (; frame; frame = frame->m_pNext) {
        if (!frame->IsOn() || (top && moves(frame))) continue;
        if (frame->GetType() == FRAME_VISUAL) {
            auto *v = static_cast<I3D_visual *>(frame);
            const auto type = v->GetVisualType();
            if ((type == I3D_VISUAL_OBJECT || type == I3D_VISUAL_LIT_OBJECT || type == I3D_VISUAL_BILLBOARD) &&
                !(v->vis_flags & VISF_PROXY) && static_cast<I3D_object *>(v)->GetMesh())
                add(static_cast<I3D_object *>(v));
        }
        if (frame->GetType() != FRAME_SECTOR) collect(frame->m_pChild, false);
    }
}
// Drawn again as the camera gets away from its middle, and now and then for what was opened, loaded or broken since.
// Sooner while a bridge's leaf turns, or it would lie in the shadow of where it was.
void updateMap(I3D_scene *scene, const float light[3]) {
    static I3D_scene *last;
    static int time;
    static S_vector at;
    map.fresh = false;
    map.on = light[0] || light[1] || light[2];
    if (!map.on) return;
    const S_vector eye = scene->current_camera->GetWorldPos(), towards(light[0], light[1], light[2]);
    const bool turned = towards.Dot(S_vector(map.towards[0], map.towards[1], map.towards[2])) < .99999f;
    const int passed = driverTickTime - time;
    if (last == scene && !turned && passed >= 0 && passed < (turning ? 100 : 2000) && (eye - at).Magnitude() < 20) return;
    last = scene;
    time = driverTickTime;
    turning = false;
    at = eye;
    S_vector across = towards.Cross(std::fabs(towards.y) < .99f ? S_vector(0.0f, 1.0f, 0.0f) : S_vector(1.0f, 0.0f, 0.0f));
    across.Normalize();
    const S_vector down = towards.Cross(across);
    // By whole texels, or the shadows' edges would shift
    const float texel = 2 * map.reach / 2048;
    const S_vector middle = across * (std::round(eye.Dot(across) / texel) * texel) +
                            down * (std::round(eye.Dot(down) / texel) * texel) + towards * eye.Dot(towards);
    memcpy(map.middle, &middle, sizeof(map.middle));
    memcpy(map.across, &across, sizeof(map.across));
    memcpy(map.down, &down, sizeof(map.down));
    memcpy(map.towards, &towards, sizeof(map.towards));
    map.parts.clear();
    map.parts.push_back({nullptr, {}});
    collect(scene->primary_sector->m_pChild, true);
    map.fresh = true;
}
}

namespace {
struct Place { float now; int time; bool alive; };
std::unordered_map<I3D_frame *, Place> places;
I3D_frame *rootOf(I3D_frame *part) {
    while (part->m_pParent && part->m_pParent->GetType() != FRAME_SECTOR) part = part->m_pParent;
    return part;
}
}
bool isAlive(I3D_frame *part) {
    const auto i = places.find(rootOf(part));
    return i != places.end() && i->second.alive;
}
float indoors(I3D_frame *part, I3D_sector *sector) {
    const float target = sector && sector != pCurrentScene->primary_sector && sector != pCurrentScene->omni_sector;
    if (!part->m_pParent || part->m_pParent->GetType() == FRAME_SECTOR) return target;
    part = rootOf(part);
    if (part->GetType() != FRAME_MODEL) return target;
    if (places.size() > 20000) places.clear();
    auto [i, added] = places.try_emplace(part, Place{target, driverTickTime, false});
    Place &p = i->second;
    const int passed = driverTickTime - p.time;
    p.time = driverTickTime;
    if (added || passed < 0 || passed > 500) {
        p.now = target;
        p.alive = alive(part->m_pChild);
    }
    else p.now += std::clamp(target - p.now, -passed / 1200.f, passed / 1200.f);    // milliseconds
    return p.alive ? 2 + p.now : p.now;
}

bool sunShining() { return shining > 0; }
void sunCasterTurned(I3D_frame *frame) {
    const S_vector away = frame->GetWorldPos() - S_vector(map.middle[0], map.middle[1], map.middle[2]);
    if (map.on && away.Magnitude() < 1.5f * map.reach) turning = true;
}

void sunRays(I3D_scene *scene) {
    shining = 0;
    const I3D_camera *camera = scene->current_camera;
    if (!g_sunRays || !camera || camera->orthogonal) return;
    updateWater(scene);

    // Rooms and tunnels are sectors of their own. Shadows know what is in one, beams only where they are seen from.
    static I3D_scene *last;
    static float outside;
    static int time;
    const float target = camera->sector == scene->primary_sector ? 1 : 0;
    const int passed = driverTickTime - time;
    if (last != scene || passed < 0 || passed > 2000) outside = target;
    else outside += (target - outside) * (1 - std::exp(-passed / 600.0f));     // milliseconds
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
    const float strength = t * t * (3 - 2*t) * std::min(color[0] + color[1] + color[2], 1.f);
    if (sun[1] <= .02f || strength <= .01f) return;
    updateMap(scene, waterSky.light);
    shining = map.on ? strength : 0;
    const float beams[] = {color[0] * outside, color[1] * outside, color[2] * outside};
    m_pD3DDevice8->SunRays(sun, waterSky.light, beams, strength, map);
}
}
