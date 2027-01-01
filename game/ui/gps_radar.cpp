// The GPS radar, the port's own: the original has a radar without streets in its place

#include "ui/gps_radar.h"
#include "ai/road_web.h"

#include "I3D/I3d_driver.h"
#include "IGraph/IGraph.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <utility>
#include <vector>

bool g_gpsRadar = false;

namespace gps_radar
{
namespace
{
const float NEAR_RANGE = 90.0f, FAR_RANGE = 170.0f;     // metres from the centre to the rim, slow and fast
const float SLOW = 8.0f, FAST = 25.0f;                  // metres in a second
const float OFF_ROUTE = 15.0f;          // how far the car can be from the way before another is looked for
const float MOVED = 20.0f;              // the same for the destination
const float OFF_ROAD = 150.0f;          // farther from any road, a place has no way to it
const uint SEARCH_TIME = 500;           // milliseconds between two searches
// How much longer a road counts where no lane goes the way driven: some places have no other way to them
const float WRONG_WAY = 4.0f;

// The depths: what is nearer than the cars' .2 is over them
const float GROUND_Z = .5f, STREET_Z = .4f, WAY_Z = .3f, MARK_Z = .1f, RIM_Z = 0.0f;

const uint GROUND_COLOR = 0xc8161b20, STREET_COLOR = 0xff5c656d, WAY_COLOR = 0xff2f9bff, RIM_COLOR = 0xffb9b3a4,
    EDGE_COLOR = 0xff101418, PLAYER_COLOR = 0xffffffff, DESTINATION_COLOR = 0xffff3b30;

// A road from one crossing to the next, or to a dead end (NEARNODE_NONE)
struct Road
{
    ushort from, to;
    uint first, count;                  // its points
    float length;
    float half_width;
    bool forth, back;                   // whether it has lanes from from to to, and the other way
};

struct Point
{
    S_vector pos;
    float along;                        // metres from its road's start
};

// A place on a road
struct Place
{
    int road;
    float along;
    float distance;                     // to it from the position asked for
};

bool built;
std::vector<Road> roads;
std::vector<Point> points;
std::vector<std::vector<int> > exits;   // each crossing's roads

std::vector<Point> way;                 // along: metres from the way's start
uint way_segment;                       // where the car is on it, and how far along
float way_along;
S_vector way_to;                        // the destination it leads to
bool searched;                          // for way_to, whether a way was found or not
uint since_search = SEARCH_TIME;
float range = NEAR_RANGE, wanted_range = NEAR_RANGE;

std::vector<TLVERTEX> batch;            // triangles

float Clamp(float v, float low, float high)
{
    return std::min(std::max(v, low), high);
}

float LaneWidth(const S_road_lanes &lanes)
{
    float width = 0.0f;
    for (const S_road_lanes::S_lane &lane : lanes.lane)
        if (lane.type != LANE_NONE)
            width += lane.width;
    return width;
}

// Walks every connection of every crossing to the road's other end, once for each road
void Build(C_roads &net)
{
    built = true;
    const auto &crossings = net.GetCrossings();
    const auto &nodes = net.GetNodes();
    exits.resize(crossings.size());
    std::vector<bool> walked(crossings.size() * ROAD_CROSSING_CONNS);
    for (uint i = 0; i < crossings.size(); i++)
    {
        for (int j = 0; j < ROAD_CROSSING_CONNS; j++)
        {
            ushort index = crossings[i].conns[j];
            if (index == NEARNODE_NONE || walked[i * ROAD_CROSSING_CONNS + j])
                continue;
            Road road;
            road.from = i;
            road.to = NEARNODE_NONE;
            road.first = points.size();
            points.push_back({crossings[i].pos, 0.0f});
            ushort prev = i;
            for (uint steps = 0; index != NEARNODE_NONE && steps <= nodes.size(); steps++)
            {
                const bool is_node = index & NEARNODE_FLAG;
                const uint n = index & NEARNODE_INDEX;
                if (n >= (is_node ? nodes.size() : crossings.size()))
                    break;
                const S_vector pos = is_node ? nodes[n].pos : crossings[n].pos;
                points.push_back({pos, points.back().along + (pos - points.back().pos).Magnitude()});
                if (!is_node)
                {
                    road.to = index;
                    break;
                }
                const ushort *conns = nodes[n].conns;
                const ushort next = conns[0] == prev ? conns[1] : conns[0];
                prev = index;
                index = next;
            }
            road.count = points.size() - road.first;
            road.length = points.back().along;
            const S_road_lanes &lanes = crossings[i].lanes[j];
            road.forth = lanes.cross != NEARNODE_NONE;
            road.back = false;
            float width = LaneWidth(lanes);
            if (road.to != NEARNODE_NONE)
            {
                for (int k = 0; k < ROAD_CROSSING_CONNS; k++)
                {
                    const uint other = road.to * ROAD_CROSSING_CONNS + k;
                    if (crossings[road.to].conns[k] != prev || walked[other] || (road.to == i && k == j))
                        continue;
                    walked[other] = true;
                    const S_road_lanes &opposite = crossings[road.to].lanes[k];
                    road.back = opposite.cross != NEARNODE_NONE;
                    width += LaneWidth(opposite);
                    break;
                }
            }
            if (road.count < 2)
            {
                points.resize(road.first);
                continue;
            }
            road.half_width = Clamp(width * .5f, 3.0f, 12.0f);
            exits[i].push_back(roads.size());
            if (road.to != NEARNODE_NONE && road.to != i)
                exits[road.to].push_back(roads.size());
            roads.push_back(road);
        }
    }
}

// The nearest point to pos on the segment from a to b, as a part of it
float Project(const S_vector &pos, const S_vector &a, const S_vector &b)
{
    const S_vector d = b - a;
    const float square = d.Dot(d);
    return square > 0.0f ? Clamp((pos - a).Dot(d) / square, 0.0f, 1.0f) : 0.0f;
}

// In three dimensions, which keeps a bridge apart from the street below
Place Nearest(const S_vector &pos)
{
    Place best = {-1, 0.0f, OFF_ROAD};
    for (uint r = 0; r < roads.size(); r++)
    {
        const Road &road = roads[r];
        for (uint i = road.first; i + 1 < road.first + road.count; i++)
        {
            const Point &a = points[i], &b = points[i + 1];
            const float part = Project(pos, a.pos, b.pos);
            const float distance = (a.pos + (b.pos - a.pos) * part - pos).Magnitude();
            if (distance < best.distance)
                best = {(int)r, a.along + (b.along - a.along) * part, distance};
        }
    }
    return best;
}

// What driving a part of a road costs
float Cost(const Road &road, float length, bool forth)
{
    return (forth ? road.forth : road.back) ? length : length * WRONG_WAY;
}

void AddToWay(const S_vector &pos)
{
    float along = 0.0f;
    if (!way.empty())
    {
        const float step = (pos - way.back().pos).Magnitude();
        if (step < .01f)
            return;
        along = way.back().along + step;
    }
    way.push_back({pos, along});
}

S_vector At(const Road &road, float along)
{
    uint i = road.first;
    while (i + 2 < road.first + road.count && points[i + 1].along < along)
        i++;
    const Point &a = points[i], &b = points[i + 1];
    const float length = b.along - a.along;
    return length > 0.0f ? a.pos + (b.pos - a.pos) * Clamp((along - a.along) / length, 0.0f, 1.0f) : a.pos;
}

// The part of a road between two places, in either direction
void AddRoad(const Road &road, float start, float end)
{
    AddToWay(At(road, start));
    if (start <= end)
    {
        for (uint i = road.first; i < road.first + road.count; i++)
            if (points[i].along > start && points[i].along < end)
                AddToWay(points[i].pos);
    }
    else
    {
        for (uint i = road.first + road.count; i-- > road.first;)
            if (points[i].along < start && points[i].along > end)
                AddToWay(points[i].pos);
    }
    AddToWay(At(road, end));
}

// The shortest way (Dijkstra's), with the lanes where there is one. The game's own C_roads::FindPath goes to the nearest crossing first,
// even if that is the wrong way.
void Search(const S_vector &from, const S_vector &to)
{
    way.clear();
    way_segment = 0;
    way_along = 0.0f;
    const Place start = Nearest(from), end = Nearest(to);
    if (start.road < 0 || end.road < 0)
        return;
    const Road &first = roads[start.road], &last = roads[end.road];
    const float NONE = 1e30f;
    float best = NONE;
    // The road the way comes to its end by: -2 stays on the first one
    int last_forth = -1;
    if (start.road == end.road)
    {
        best = Cost(first, fabsf(end.along - start.along), end.along >= start.along);
        last_forth = -2;
    }
    std::vector<float> cost(exits.size(), NONE);
    std::vector<int> by(exits.size(), -1);
    typedef std::pair<float, int> Entry;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry> > queue;
    auto reach = [&](ushort crossing, float c, int road) {
        if (crossing != NEARNODE_NONE && c < cost[crossing])
        {
            cost[crossing] = c;
            by[crossing] = road;
            queue.push(Entry(c, crossing));
        }
    };
    const float first_forth = Cost(first, first.length - start.along, true);
    reach(first.to, first_forth, -1);
    reach(first.from, Cost(first, start.along, false), -1);
    const float end_forth = Cost(last, end.along, true), end_back = Cost(last, last.length - end.along, false);
    while (!queue.empty())
    {
        const Entry entry = queue.top();
        queue.pop();
        if (entry.first >= best)
            break;
        const int crossing = entry.second;
        if (entry.first > cost[crossing])
            continue;
        if (crossing == last.from && entry.first + end_forth < best)
        {
            best = entry.first + end_forth;
            last_forth = 1;
        }
        if (crossing == last.to && entry.first + end_back < best)
        {
            best = entry.first + end_back;
            last_forth = 0;
        }
        for (int r : exits[crossing])
        {
            const Road &road = roads[r];
            if (road.from == crossing)
                reach(road.to, entry.first + Cost(road, road.length, true), r);
            if (road.to == crossing)
                reach(road.from, entry.first + Cost(road, road.length, false), r);
        }
    }
    if (last_forth == -1)
        return;
    if (last_forth == -2)
    {
        AddRoad(first, start.along, end.along);
        return;
    }
    // Back from the end to the first crossing
    std::vector<int> crossings;
    int crossing = last_forth ? last.from : last.to;
    crossings.push_back(crossing);
    while (by[crossing] >= 0)
    {
        const Road &road = roads[by[crossing]];
        crossing = road.from == crossing ? road.to : road.from;
        crossings.push_back(crossing);
    }
    // Both ends of the first road can be the same crossing: the end the cost is of
    const bool forth = first.to == crossing && cost[crossing] == first_forth;
    AddRoad(first, start.along, forth ? first.length : 0.0f);
    for (uint i = crossings.size() - 1; i-- > 0;)
    {
        const Road &road = roads[by[crossings[i]]];
        if (road.to == crossings[i])
            AddRoad(road, 0.0f, road.length);
        else
            AddRoad(road, road.length, 0.0f);
    }
    AddRoad(last, last_forth ? 0.0f : last.length, end.along);
}

// Where the car is on the way, and how far from it
float Follow(const S_vector &pos)
{
    float best = 1e30f;
    for (uint i = 0; i + 1 < way.size(); i++)
    {
        const Point &a = way[i], &b = way[i + 1];
        const float part = Project(pos, a.pos, b.pos);
        const float distance = (a.pos + (b.pos - a.pos) * part - pos).Magnitude();
        if (distance < best)
        {
            best = distance;
            way_segment = i;
            way_along = a.along + (b.along - a.along) * part;
        }
    }
    return best;
}

S_vector2 OnScreen(const View &view, const S_vector &pos)
{
    const S_vector p = pos * view.matrix;
    return S_vector2(view.centre.x + p.x * view.scale, view.centre.y - p.z * view.scale);
}

void Vertex(float x, float y, float z, uint color)
{
    TLVERTEX v = {x, y, z, 1.0f, color, 0, 0.0f, 0.0f};
    batch.push_back(v);
}

void Triangle(const S_vector2 &a, const S_vector2 &b, const S_vector2 &c, float z, uint color)
{
    Vertex(a.x, a.y, z, color);
    Vertex(b.x, b.y, z, color);
    Vertex(c.x, c.y, z, color);
}

S_vector2 OnCircle(const S_vector2 &centre, float radius, int i, int sides)
{
    const float angle = 2.0f * PI * i / sides;
    return S_vector2(centre.x + cosf(angle) * radius, centre.y + sinf(angle) * radius);
}

void Disc(const S_vector2 &centre, float radius, int sides, float z, uint color)
{
    for (int i = 0; i < sides; i++)
        Triangle(centre, OnCircle(centre, radius, i, sides), OnCircle(centre, radius, i + 1, sides), z, color);
}

void Ring(const S_vector2 &centre, float inner, float outer, int sides, float z, uint color)
{
    for (int i = 0; i < sides; i++)
    {
        const S_vector2 a = OnCircle(centre, inner, i, sides), b = OnCircle(centre, outer, i, sides),
            c = OnCircle(centre, inner, i + 1, sides), d = OnCircle(centre, outer, i + 1, sides);
        Triangle(a, b, c, z, color);
        Triangle(c, b, d, z, color);
    }
}

// A thick line with round ends, unless it is all outside the map
void Line(const View &view, const S_vector2 &a, const S_vector2 &b, float half_width, float z, uint color)
{
    const float reach = view.radius + half_width;
    const float dx = b.x - a.x, dy = b.y - a.y, square = dx * dx + dy * dy;
    const float part = square > 0.0f
        ? Clamp(((view.centre.x - a.x) * dx + (view.centre.y - a.y) * dy) / square, 0.0f, 1.0f) : 0.0f;
    const float x = a.x + dx * part - view.centre.x, y = a.y + dy * part - view.centre.y;
    if (x * x + y * y > reach * reach)
        return;
    if (square > 0.0f)
    {
        const float side = half_width / sqrtf(square), sx = -dy * side, sy = dx * side;
        const S_vector2 a0(a.x + sx, a.y + sy), a1(a.x - sx, a.y - sy), b0(b.x + sx, b.y + sy), b1(b.x - sx, b.y - sy);
        Triangle(a0, a1, b0, z, color);
        Triangle(a1, b1, b0, z, color);
    }
    Disc(a, half_width, 12, z, color);
    Disc(b, half_width, 12, z, color);
}

void Flush()
{
    if (!batch.empty())
        igraph->DrawPrimitiveList(PT_TRIANGLELIST, batch.size() / 3, &batch[0], LS3D_STREAM_TLVERTEX);
    batch.clear();
}
}

void Reset()
{
    built = false;
    roads.clear();
    points.clear();
    exits.clear();
    way.clear();
    searched = false;
    since_search = SEARCH_TIME;
    range = wanted_range = NEAR_RANGE;
}

void Tick(uint time)
{
    since_search = std::min(since_search + time, SEARCH_TIME);
    range += (wanted_range - range) * (1.0f - expf(time * -.001f));
}

float Range()
{
    return range;
}

void Update(C_roads *net, const S_vector &from, const S_vector *to, float speed)
{
    wanted_range = NEAR_RANGE + (FAR_RANGE - NEAR_RANGE) * Clamp((speed - SLOW) / (FAST - SLOW), 0.0f, 1.0f);
    if (net && !built)
        Build(*net);
    if (!to || roads.empty())
    {
        way.clear();
        searched = false;
        return;
    }
    const bool moved = !searched || (*to - way_to).Magnitude() > MOVED;
    if (!moved && Follow(from) <= OFF_ROUTE)
        return;
    // A new destination doesn't wait
    if (searched && since_search < SEARCH_TIME)
        return;
    since_search = 0;
    searched = true;
    way_to = *to;
    Search(from, *to);
    Follow(from);
}

float Distance()
{
    return way.size() < 2 ? -1.0f : way.back().along - way_along;
}

void DrawGround(const View &view)
{
    igraph->SetTexture(NULL);
    Disc(view.centre, view.radius, 64, GROUND_Z, GROUND_COLOR);
    // Nearly invisible, at the front of the z-buffer, as radarclp.bmp: past the square's corners
    Ring(view.centre, view.radius, view.radius * 1.5f, 64, RIM_Z, 0x1000000);
    Flush();
}

void DrawStreets(const View &view)
{
    for (const Road &road : roads)
    {
        S_vector2 a = OnScreen(view, points[road.first].pos);
        const float half_width = std::max(road.half_width * view.scale, view.unit);
        for (uint i = road.first + 1; i < road.first + road.count; i++)
        {
            const S_vector2 b = OnScreen(view, points[i].pos);
            Line(view, a, b, half_width, STREET_Z, STREET_COLOR);
            a = b;
        }
    }
    if (way.size() > 1)
    {
        const Point &p = way[way_segment], &q = way[way_segment + 1];
        const float length = q.along - p.along;
        S_vector2 a = OnScreen(view, p.pos + (q.pos - p.pos) * (length > 0.0f ? (way_along - p.along) / length : 0.0f));
        for (uint i = way_segment + 1; i < way.size(); i++)
        {
            const S_vector2 b = OnScreen(view, way[i].pos);
            Line(view, a, b, view.unit * 2.2f, WAY_Z, WAY_COLOR);
            a = b;
        }
    }
    Flush();
}

void DrawMarks(const View &view, const S_vector &player, const S_vector &dir, const S_vector *to)
{
    Ring(view.centre, view.radius - view.unit * 1.5f, view.radius, 64, RIM_Z, RIM_COLOR);
    if (to)
    {
        const float size = view.unit * 4.5f, reach = view.radius - size - view.unit * 2.0f;
        S_vector2 p = OnScreen(view, *to);
        const float x = p.x - view.centre.x, y = p.y - view.centre.y, away = sqrtf(x * x + y * y);
        if (away > reach)
            p = S_vector2(view.centre.x + x * reach / away, view.centre.y + y * reach / away);
        Disc(p, size, 24, MARK_Z, EDGE_COLOR);
        Disc(p, size - view.unit, 24, MARK_Z, DESTINATION_COLOR);
        Disc(p, size * .3f, 16, MARK_Z, PLAYER_COLOR);
    }
    const S_vector2 p = OnScreen(view, player), q = OnScreen(view, player + dir);
    float x = q.x - p.x, y = q.y - p.y;
    const float length = sqrtf(x * x + y * y);
    if (length > 0.0f)
    {
        x /= length;
        y /= length;
        for (int i = 0; i < 2; i++)
        {
            const float s = view.unit * (i ? 1.0f : 1.35f);
            const uint color = i ? PLAYER_COLOR : EDGE_COLOR;
            auto at = [&](float forward, float side) {
                return S_vector2(p.x + (x * forward - y * side) * s, p.y + (y * forward + x * side) * s);
            };
            Triangle(at(7.0f, 0.0f), at(-5.0f, 5.0f), at(-2.5f, 0.0f), MARK_Z, color);
            Triangle(at(7.0f, 0.0f), at(-2.5f, 0.0f), at(-5.0f, -5.0f), MARK_Z, color);
        }
    }
    Flush();
}
}
