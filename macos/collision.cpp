#include "collision.h"
#include "collision/g_c_glob.h"
#include "mission/Mission.h"
#include "rw_data.h"
#include <algorithm>
#include <memory>
#include <stdexcept>
#include <vector>

// The Win32 loader fixes up a packed image in place. On arm64, both pointers
// and the offsets of subsequent members differ from their on-disk layout.
namespace mafia {
namespace {
struct Level : tCollisionLevel {
    std::vector<float> grid;
    std::vector<g_volume_triface> faces;
    std::vector<g_volume_aabb> boxes;
    std::vector<g_volume_xtobb> extended;
    std::vector<g_volume_cylinder> pillars;
    std::vector<g_volume_obb> oriented;
    std::vector<g_volume_sphere> balls;
    std::vector<S_vector> points;
    std::vector<tCollTreeLevel> cellData;
    std::vector<tCollTreeLevel *> rows;
    std::vector<g_volume_triface *> entries;
    std::vector<uchar> bytes;
};
struct Reader {
    uchar *data;
    size_t size, pos = 0;
    uchar *take(size_t n) {
        if (n > size-pos) throw std::runtime_error("Truncated KLZ");
        auto p = data+pos;
        pos += n;
        return p;
    }
    uint word() {
        uint n;
        memcpy(&n, take(4), 4);
        return n;
    }
    template<class T> T *copy(std::vector<T> &dst, size_t count) {
        if (!count) return nullptr;
        auto src = take(count*sizeof(T));
        dst.resize(count);
        memcpy(dst.data(), src, count*sizeof(T));
        return dst.data();
    }
};
struct Mesh { I3D_frame *frame; I3D_vertex *vertices; uint count; };
template<size_t DiskSize, class T> T *volumes(Reader &r, std::vector<T> &out, uint n, const std::vector<Mesh> &mesh) {
    if (!n) return nullptr;
    if (n > r.size/DiskSize) throw std::runtime_error("Invalid KLZ volume count");
    out.resize(n);
    for (auto &v : out) {
        v.flags = r.word();
        v.frame = mesh.at(r.word()).frame;
        constexpr size_t offset = offsetof(T, frame) + sizeof(v.frame);
        static_assert(offset + DiskSize-8 <= sizeof(T));
        auto tail = reinterpret_cast<uchar *>(&v) + offset;
        memcpy(tail, r.take(DiskSize-8), DiskSize-8);
    }
    return out.data();
}
template<class T> g_volume_triface *entry(std::vector<T> &a, uint offset, uint stride) {
    if (offset % stride) throw std::runtime_error("Unaligned KLZ volume");
    return reinterpret_cast<g_volume_triface *>(&a.at(offset/stride));
}
g_volume_triface *entry(Level &l, uint value) {
    auto offset = value & VOLENTRY_OFFSET;
    switch (value >> VOLENTRY_TYPE_SHIFT) {
        case VOLTYPE_TRIFACE: return entry(l.faces, offset, 0x20);
        case VOLTYPE_AABB: return entry(l.boxes, offset, 0x20);
        case VOLTYPE_XTOBB: return entry(l.extended, offset, 0xb8);
        case VOLTYPE_CYLINDER: return entry(l.pillars, offset, 0x14);
        case VOLTYPE_OBB: return entry(l.oriented, offset, 0xa0);
        case VOLTYPE_SPHERE: return entry(l.balls, offset, 0x18);
        default: throw std::runtime_error("Unknown KLZ volume");
    }
}
bool degenerate(g_volume_triface &f) {
    auto v = f.vertices;
    for (int i=0; i<3; ++i)
        if ((*v[i] - *v[(i+1)%3]).Magnitude2() < MRG_ZERO) return true;
    int flat = 0;
    for (int i=0; i<3; ++i) {
        float a = (&v[0]->x)[i], b = (&v[1]->x)[i], c = (&v[2]->x)[i];
        if (std::max({a,b,c}) - std::min({a,b,c}) < MRG_ZERO) ++flat;
    }
    return flat > 1;
}
}
void freeCollision(tCollisionLevel *l) { delete static_cast<Level *>(l); }
tCollisionLevel *loadCollision(int file, unsigned &size) {
    auto owner = std::make_unique<Level>();
    auto &l = *owner;
    size = dtaSeek(file, 0, SEEK_END);
    dtaSeek(file, 0, SEEK_SET);
    l.bytes.resize(size);
    uint got = dtaRead(file, l.bytes.data(), size);
    dtaClose(file);
    Reader r{l.bytes.data(), got};
    S_klz_header h;
    memcpy(&h, r.take(sizeof(h)), sizeof(h));
    if (h.magic != KLZ_MAGIC || h.data_offset > got || h.num_frames > got/4)
        throw std::runtime_error("Invalid KLZ header");
    size = got-h.data_offset;
    std::vector<Mesh> meshes(h.num_frames);
    for (auto &m : meshes) {
        uint offset = r.word();
        if (size_t(offset)+4 >= h.data_offset || !memchr(r.data+offset+4, 0, h.data_offset-offset-4))
            throw std::runtime_error("Invalid KLZ frame name");
        Reader record{r.data+offset, h.data_offset-offset};
        uint flags = record.word();
        auto name = reinterpret_cast<char *>(record.data+4);
        auto p = driver->FindFrameFast(act_mission->GetScene(), name);
        if (flags & KLZF_VISUAL) {
            if (p && p->GetType() != FRAME_VISUAL) p = nullptr;
            if (p) static_cast<I3D_visual *>(p)->SetSpace(true);
        }
        m.frame = p;
        if (p && p->GetType() == FRAME_VISUAL && static_cast<I3D_visual *>(p)->GetVisualType() != I3D_VISUAL_MIRROR) {
            auto mesh = static_cast<I3D_object *>(p)->GetMesh();
            if (mesh && mesh->GetLOD(0)) {
                auto lod = mesh->GetLOD(0);
                m.vertices = lod->LockVertices(I3DMESHLOCK_READONLY);
                m.count = lod->num_vertices;
            }
        }
    }
    r.pos = h.data_offset;
    static_assert(sizeof(S_vector) == 12 && sizeof(S_matrix) == 64);
    static_assert(offsetof(tCollisionLevel, dyn_cell_size) + sizeof(float) == 0x24);
    memcpy(static_cast<tCollisionLevel *>(&l), r.take(0x24), 0x24);
    r.take(12);
    auto count = [&]() { uint n = r.word(); r.take(4); return n; };
    l.num_trifaces = count();
    l.num_xtobbs = count();
    l.num_aabbs = count();
    l.num_spheres = count();
    l.num_obbs = count();
    l.num_cylinders = count();
    l.num_vertices = count();
    if (l.width <= 0 || l.height <= 0 || size_t(l.width)*l.height > size/16)
        throw std::runtime_error("Invalid KLZ grid");
    l.grid_x = r.copy(l.grid, size_t(l.width)+l.height+3);
    l.grid_z = l.grid_x + l.width+1;
    auto faces = r.take(size_t(l.num_trifaces)*0x20);
    l.aabbs = volumes<0x20>(r, l.boxes, l.num_aabbs, meshes);
    l.xtobbs = volumes<0xb8>(r, l.extended, l.num_xtobbs, meshes);
    l.cylinders = volumes<0x14>(r, l.pillars, l.num_cylinders, meshes);
    l.obbs = volumes<0xa0>(r, l.oriented, l.num_obbs, meshes);
    l.spheres = volumes<0x18>(r, l.balls, l.num_spheres, meshes);
    l.vertices = r.copy(l.points, l.num_vertices);
    r.take(4);
    l.faces.resize(l.num_trifaces);
    l.trifaces = l.faces.data();
    for (auto &f : l.faces) {
        uint indices[3];
        memcpy(&f.flags, faces, 4);
        memcpy(indices, faces+4, 12);
        memcpy(&f.normal, faces+16, sizeof(f.normal));
        memcpy(&f.d, faces+28, sizeof(f.d));
        faces += 0x20;
        uint frame = indices[0] >> 16;
        if (frame == KLZ_LEVEL_VERTICES) {
            for (int i=0; i<3; ++i) f.vertices[i] = &l.points.at(indices[i]&KLZ_VERTEX_INDEX);
        } else {
            auto &m = meshes.at(frame);
            if (!m.vertices) { f.flags = VOLF_DISABLED; continue; }
            for (int i=0; i<3; ++i) {
                unsigned v = indices[i]&KLZ_VERTEX_INDEX;
                if (v >= m.count) throw std::runtime_error("Invalid KLZ vertex");
                f.vertices[i] = &m.vertices[v].pos;
            }
            if (degenerate(f)) f.flags = VOLF_DISABLED;
        }
    }
    l.cellData.resize(size_t(l.width)*l.height);
    l.entries.reserve((r.size-r.pos)/4);
    for (auto &cell : l.cellData) {
        l.rows.push_back(&cell);
        cell.num_volumes = r.word();
        r.take(8);
        memcpy(&cell.max_y, r.take(4), 4);
        cell.volumes = l.entries.data()+l.entries.size();
        for (uint j=0; j<cell.num_volumes; ++j) l.entries.push_back(entry(l, r.word()));
        cell.unknown_8 = r.take((cell.num_volumes+3)&~3u);
    }
    l.cells = l.rows.data();
    return owner.release();
}
}
