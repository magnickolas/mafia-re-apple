#include "cars.h"
#include "collision/g_c_glob.h"
#include "I3D/I3D.h"
#include <cmath>
#include <unordered_map>

extern int driverTickTime;
bool g_carReflections = false;

namespace mafia {
float carSky = 0;

namespace {
I3D_frame *rootOf(I3D_frame *part) {
    while (part->m_pParent && part->m_pParent->GetType() != FRAME_SECTOR) part = part->m_pParent;
    return part;
}
struct Cover {
    S_vector pos;           // where the lines were last tested from
    float target, now;
    int time;               // of the last call
};
std::unordered_map<I3D_frame *, Cover> covers;
// How much of the road under and around the car has no roof, bridge or tunnel over it, the nearer the more it counts:
// a tunnel starts to show before its entrance and is all there is only well inside
float test(const S_vector &pos, const S_vector &ahead) {
    constexpr float apart = 3.0f, up = 25.0f;
    constexpr int far = 5;
    auto open = [](const S_vector &from) {
        S_vector hit, normal;
        return !gifCollision.TestLineV(from, S_vector(0.0f, up, 0.0f), &hit, &normal, COLF_ALL, 0);
    };
    const S_vector middle(pos.x, pos.y + 1.5f, pos.z);
    float all = 1, sum = open(middle);
    for (float side : {apart, -apart}) {
        const S_vector step = ahead * side;
        S_vector from = middle;
        for (int i = 1; i <= far; ++i) {
            S_vector hit, normal;
            // What is behind a wall doesn't matter
            if (gifCollision.TestLineH(from, step, &hit, &normal, COLF_ALL, 0)) break;
            from += step;
            const float weight = .5f + .5f * std::cos(float(M_PI) * i / (far + 1));
            all += weight;
            if (open(from)) sum += weight;
        }
    }
    return sum / all;
}
}

float openSky(I3D_frame *part) {
    I3D_frame *root = rootOf(part);
    const S_vector pos = root->GetWorldPos();
    const int time = driverTickTime;
    if (covers.size() > 200)
        for (auto i = covers.begin(); i != covers.end();)
            i = std::abs(time - i->second.time) > 2000 ? covers.erase(i) : std::next(i);
    auto [i, added] = covers.try_emplace(root);
    Cover &c = i->second;
    const float moved = added ? 0 : (pos - c.pos).Magnitude();
    if (added || moved > 20.0f || std::abs(time - c.time) > 2000) {
        c = {pos, 0, 0, time};
        c.target = c.now = test(pos, root->GetWorldDir());
        return c.now;
    }
    if (moved > 0.5f) {
        c.pos = pos;
        c.target = test(pos, root->GetWorldDir());
    }
    c.now += (c.target - c.now) * (1 - std::exp((c.time - time) / 350.0f));     // milliseconds
    c.time = time;
    return c.now;
}

bool isCar(I3D_frame *part) {
    const auto i = covers.find(rootOf(part));
    return i != covers.end() && std::abs(driverTickTime - i->second.time) < 500;
}
}
