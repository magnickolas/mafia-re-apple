#include <d3d8.h>
#include "host.h"
#include "display.h"
#include "sun.h"
#include "water.h"
#include "cars.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

HRESULT D3DBuffer::Lock(UINT start, UINT size, BYTE **out, DWORD) {
    if (!out || size_t(start) + size > bytes.size()) return D3DERR_INVALIDCALL;
    *out = bytes.data() + start;
    return S_OK;
}

namespace {
int pixelSize(D3DFORMAT f) {
    switch (f) {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: return 4;
    case D3DFMT_R8G8B8: return 3;
    case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
    case D3DFMT_R5G6B5: case D3DFMT_D16_LOCKABLE: return 2;
    case D3DFMT_L8: case D3DFMT_A8: return 1;
    default: return 0;
    }
}
bool inside(const RECT &r, const D3DSURFACE_DESC &d) {
    return r.left >= 0 && r.top >= 0 && r.right > r.left && r.bottom > r.top &&
        unsigned(r.right) <= d.Width && unsigned(r.bottom) <= d.Height;
}
// A small picture stretched over metres, such as a headlight's 64 x 64 one, enlarged to size x size with a Gaussian blur
// that hides its texels and thin lines, and faded out at the borders, where the projection ends.
std::vector<uint32_t> soften(const uint32_t *in, int w, int h, int size) {
    auto weights = [size](int n) {
        const float sigma = n / 25.6f;
        std::vector<float> k(size_t(size) * n);
        for (int i = 0; i < size; ++i) {
            float *row = &k[size_t(i) * n], sum = 0;
            for (int j = 0; j < n; ++j) {
                float d = (j + .5f - (i + .5f) * n / size) / sigma;
                sum += row[j] = std::exp(-.5f * d * d);
            }
            float edge = std::min(1.f, std::min(i + .5f, size - i - .5f) / size * 8);
            for (int j = 0; j < n; ++j) row[j] *= edge * edge * (3 - 2*edge) / sum;
        }
        return k;
    };
    const auto across = weights(w), down = weights(h);
    std::vector<std::array<float, 4>> rows(size_t(size) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < size; ++x)
            for (int j = 0; j < w; ++j)
                for (int c = 0; c < 4; ++c)
                    rows[size_t(y)*size + x][c] += across[size_t(x)*w + j] * (in[y*w + j] >> c*8 & 255);
    std::vector<uint32_t> out(size_t(size) * size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            float sum[4] = {};
            for (int j = 0; j < h; ++j)
                for (int c = 0; c < 4; ++c) sum[c] += down[size_t(y)*h + j] * rows[size_t(j)*size + x][c];
            for (int c = 0; c < 4; ++c) out[size_t(y)*size + x] |= uint32_t(sum[c] + .5f) << c*8;
        }
    return out;
}
inline uint32_t argb(D3DFORMAT format, const BYTE *data, size_t i) {
    unsigned v = pixelSize(format) == 2 ? reinterpret_cast<const uint16_t *>(data)[i] : 0;
    unsigned r = 255, g = 255, b = 255, a = 255;
    switch (format) {
    case D3DFMT_A8R8G8B8: return reinterpret_cast<const uint32_t *>(data)[i];
    case D3DFMT_X8R8G8B8: return reinterpret_cast<const uint32_t *>(data)[i] | 0xff000000;
    case D3DFMT_R8G8B8: b = data[i*3]; g = data[i*3+1]; r = data[i*3+2]; break;
    case D3DFMT_A8: a = data[i]; break;
    case D3DFMT_L8: r = g = b = data[i]; break;
    case D3DFMT_A4R4G4B4: a = (v >> 12)*17; [[fallthrough]];
    case D3DFMT_X4R4G4B4: r = ((v>>8)&15)*17; g = ((v>>4)&15)*17; b = (v&15)*17; break;
    case D3DFMT_A1R5G5B5: a = v & 0x8000 ? 255 : 0; [[fallthrough]];
    case D3DFMT_X1R5G5B5: r = ((v>>10)&31)*255/31; g = ((v>>5)&31)*255/31; b = (v&31)*255/31; break;
    case D3DFMT_R5G6B5: r = (v>>11)*255/31; g = ((v>>5)&63)*255/63; b = (v&31)*255/31; break;
    default: break;
    }
    return (a<<24) | (r<<16) | (g<<8) | b;
}
void *prepare(IDirect3DTexture8 *t) {
    if (!t) return nullptr;
    if (t->native && std::none_of(t->levels.begin(), t->levels.end(), [](auto s) { return s->dirty; }))
        return t->native;
    // In-flight command buffers may still sample the previous contents.
    metal::release(t->native);
    auto &base = t->levels.front()->desc;
    constexpr int softLevels = 8, softSize = 1 << (softLevels - 1);
    t->native = t->soft ? metal::texture(softSize, softSize, softLevels)
                        : metal::texture(base.Width, base.Height, t->levels.size());
    std::vector<uint32_t> pixels;
    int level = 0;
    for (auto s : t->levels) {
        const auto &d = s->desc;
        const BYTE *data = s->bytes.data();
        if (d.Format != D3DFMT_A8R8G8B8) {
            pixels.resize(d.Width*d.Height);
            if (d.Format == D3DFMT_A4R4G4B4) {  // the shadows', new each frame
                auto *in = reinterpret_cast<const uint16_t *>(data);
                for (size_t i = 0; i < pixels.size(); ++i) {
                    const uint32_t v = in[i];
                    pixels[i] = ((v & 0xf000) << 12 | (v & 0xf00) << 8 | (v & 0xf0) << 4 | (v & 15)) * 17;
                }
            } else
                for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = argb(d.Format, data, i);
            data = reinterpret_cast<const BYTE *>(pixels.data());
        }
        if (!t->soft)
            metal::upload(t->native, level++, d.Width, d.Height, data);
        else if (s == t->levels.front())
            for (int i = 0; i < softLevels; ++i) {
                auto out = soften(reinterpret_cast<const uint32_t *>(data), d.Width, d.Height, softSize >> i);
                metal::upload(t->native, i, softSize >> i, softSize >> i, out.data());
            }
        s->dirty = false;
    }
    return t->native;
}
template<class T> void bindResource(T *&slot, T *value) {
    if (value) value->AddRef();
    if (slot) slot->Release();
    slot = value;
}
float asFloat(DWORD n) {
    float x;
    memcpy(&x, &n, 4);
    return x;
}
D3DMATRIX product(const D3DMATRIX &a, const D3DMATRIX &b) {
    D3DMATRIX m = {};
    for (int i=0; i<4; ++i)
        for (int j=0; j<4; ++j)
            for (int k=0; k<4; ++k)
                m.m[i][j] += a.m[i][k] * b.m[k][j];
    return m;
}
// world * view * projection in double precision, for vertices relative to the camera's place in the model (eye).
// Some of the maps' objects overlap in the same plane, as the ends of two hedges do at a corner. Rounding would choose
// between them for every pixel and frame anew; an object's place, which stays, chooses here once.
float layerOf(const D3DMATRIX &world, unsigned part) {
    uint32_t bits[16], turn = 2166136261u;
    static_assert(sizeof(bits) == sizeof(world.m));
    memcpy(bits, world.m, sizeof(bits));
    for (int i=0; i<12; ++i) turn = (turn ^ bits[i] ^ (bits[i] >> 15)) * 16777619u;
    // A quarter apart, which rounding still can't bridge. The place counts in millimetres, not in the hash: some objects
    // have a copy a few beside them, which has to get another one. So do a building's sections, a round number of
    // centimetres apart: a prime number of layers keeps those from repeating.
    const auto place = std::llround((world.m[3][0] + 3. * world.m[3][1] + 7. * world.m[3][2]) * 1000);
    // An object's own parts can overlap too. They get neighbouring ones, never the first after the last, so that what's
    // modelled just in front of another part stays there.
    return (((turn ^ (turn >> 13)) + uint32_t(place)) % 53 + part) / 4.f;
}

// Thousands of metres from the origin, the float product and the vertices' large coordinates are off by a different
// hundredth of a millimetre for every object and view: enough to shake the line where two surfaces cross at a shallow
// angle, and to make near-coplanar ones flicker.
// The depth is reversed, 1 at the near plane and 0 at the far one (metal.mm): w - z, taken here before the rounding.
void eyeTransform(const D3DMATRIX &world, const D3DMATRIX &view, const D3DMATRIX &projection, float *eye,
                  float *transform) {
    double wv[4][4] = {}, m[4][4] = {};
    for (int i=0; i<4; ++i)
        for (int j=0; j<4; ++j)
            for (int k=0; k<4; ++k)
                wv[i][j] += double(world.m[i][k]) * view.m[k][j];
    for (int i=0; i<4; ++i)
        for (int j=0; j<4; ++j)
            for (int k=0; k<4; ++k)
                m[i][j] += wv[i][k] * projection.m[k][j];
    for (int i=0; i<4; ++i) m[i][2] = m[i][3] - m[i][2];
    // The point that world * view takes to 0, by Cramer's rule; the origin for a flat or a projecting matrix
    auto cross = [](const double *a, const double *b, double *c) {
        for (int i=0; i<3; ++i) c[i] = a[(i+1)%3]*b[(i+2)%3] - a[(i+2)%3]*b[(i+1)%3];
    };
    auto dot = [](const double *a, const double *b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; };
    double c[3][3];
    for (int i=0; i<3; ++i) cross(wv[(i+1)%3], wv[(i+2)%3], c[i]);
    double det = dot(wv[0], c[0]);
    bool affine = !wv[0][3] && !wv[1][3] && !wv[2][3];
    for (int i=0; i<3; ++i) {
        double e = affine && det ? -dot(wv[3], c[i]) / det : 0;
        eye[i] = std::isfinite(e) && fabs(e) < 1e6 ? float(e) : 0;
    }
    for (int j=0; j<4; ++j) {
        for (int i=0; i<3; ++i) {
            m[3][j] += eye[i] * m[i][j];
            transform[4*i+j] = float(m[i][j]);
        }
        transform[12+j] = float(m[3][j]);
    }
}
// Whether these triangles lie flat, as open water does and the same texture on a wall doesn't
bool level(const D3DMATRIX &world, const BYTE *vertices, unsigned stride, const uint16_t *idx, unsigned count) {
    auto at = [&](unsigned i) {
        auto p = reinterpret_cast<const float *>(vertices + size_t(idx ? idx[i] : i) * stride);
        std::array<float, 3> q;
        for (int j=0; j<3; ++j) q[j] = p[0]*world.m[0][j] + p[1]*world.m[1][j] + p[2]*world.m[2][j];
        return q;
    };
    float up = 0, all = 0;
    for (unsigned i=0; i+2<count; i+=3) {
        auto a = at(i), b = at(i+1), c = at(i+2);
        for (int j=0; j<3; ++j) b[j] -= a[j], c[j] -= a[j];
        float x = b[1]*c[2] - b[2]*c[1], y = b[2]*c[0] - b[0]*c[2], z = b[0]*c[1] - b[1]*c[0];
        up += fabsf(y);
        all += std::sqrt(x*x + y*y + z*z);
    }
    return up > .9f * all;
}
unsigned vertexCount(D3DPRIMITIVETYPE primitive, UINT n) {
    switch (primitive) {
        case D3DPT_POINTLIST: return n;
        case D3DPT_LINELIST: return n*2;
        case D3DPT_LINESTRIP: return n+1;
        case D3DPT_TRIANGLELIST: return n*3;
        default: return n+2;
    }
}
}

uint32_t mafia::texel(const IDirect3DSurface8 &s, size_t i) { return argb(s.desc.Format, s.bytes.data(), i); }

IDirect3DSurface8::IDirect3DSurface8(UINT w, UINT h, D3DFORMAT f) : pitch(w*pixelSize(f)) {
    desc.Width = w;
    desc.Height = h;
    desc.Type = D3DRTYPE_SURFACE;
    desc.Format = f;
    desc.Size = h*pitch;
    bytes.resize(desc.Size);
}
HRESULT IDirect3DSurface8::LockRect(D3DLOCKED_RECT *out, const RECT *r, DWORD flags) {
    if (!out || (r && !inside(*r, desc))) return D3DERR_INVALIDCALL;
    out->Pitch = pitch;
    out->pBits = bytes.data() + (r ? r->top*pitch + r->left*pixelSize(desc.Format) : 0);
    if (!(flags & D3DLOCK_READONLY)) dirty = true;
    return S_OK;
}
HRESULT IDirect3DSurface8::UnlockRect() { return S_OK; }
IDirect3DTexture8::~IDirect3DTexture8() {
    for (auto s : levels) s->Release();
    metal::release(native);
}
HRESULT IDirect3DTexture8::GetLevelDesc(UINT i, D3DSURFACE_DESC *d) {
    return i < levels.size() ? levels[i]->GetDesc(d) : D3DERR_INVALIDCALL;
}
HRESULT IDirect3DTexture8::GetSurfaceLevel(UINT i, IDirect3DSurface8 **s) {
    if (i >= levels.size()) return D3DERR_INVALIDCALL;
    *s = levels[i];
    (*s)->AddRef();
    return S_OK;
}
HRESULT IDirect3DTexture8::LockRect(UINT i, D3DLOCKED_RECT *out, const RECT *r, DWORD flags) {
    return i < levels.size() ? levels[i]->LockRect(out, r, flags) : D3DERR_INVALIDCALL;
}
HRESULT IDirect3DTexture8::UnlockRect(UINT i) {
    return i < levels.size() ? levels[i]->UnlockRect() : D3DERR_INVALIDCALL;
}
void IDirect3DTexture8::setSoft() {
    if (soft) return;
    soft = true;
    levels[0]->dirty = true;
}
HRESULT IDirect3DTexture8::AddDirtyRect(const RECT *) { levels[0]->dirty = true; return S_OK; }

struct IDirect3DDevice8::Context {
    struct States {
        DWORD rs[256] = {};
        DWORD stage[2][32] = {};
        DWORD fvf = 0;
    } state;
    // IGraph records one reset block. Leave every state it did not set (e.g.
    // the texture filters configured later in Init) alone on playback.
    struct Assignment { DWORD *slot; DWORD value; };
    std::vector<Assignment> block;
    bool recording = false;
    void set(DWORD &slot, DWORD value) {
        if (recording) block.push_back({&slot, value});
        else slot = value;
    }
    D3DVIEWPORT8 viewport = {0, 0, UINT(metal::width()), UINT(metal::height()), 0, 1};
    D3DMATRIX world = {}, view = {}, projection = {};
    D3DGAMMARAMP ramp;
    IDirect3DTexture8 *textures[2] = {};
    IDirect3DIndexBuffer8 *ib = nullptr;
    IDirect3DVertexBuffer8 *vb = nullptr;
    UINT base = 0, stride = 0;
    std::vector<uint16_t> fan;
    Context() {
        for (int i=0; i<4; ++i) world.m[i][i] = view.m[i][i] = projection.m[i][i] = 1;
        for (int i=0; i<256; ++i) ramp.red[i] = ramp.green[i] = ramp.blue[i] = i*257;
        state.rs[D3DRS_ZENABLE] = state.rs[D3DRS_ZWRITEENABLE] = TRUE;
        state.rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    }
    ~Context() {
        if (vb) vb->Release();
        if (ib) ib->Release();
        for (auto t : textures) if (t) t->Release();
        metal::release(sky);
    }
    D3DMATRIX transform() const { return product(product(world, view), projection); }

    void *sky = nullptr;  // mafia::waterSky's pixels
    unsigned skyVersion = 0;
    metal::Water water;
    void addWater(metal::State &s) {
        const auto &from = mafia::waterSky;
        if (!sky || skyVersion != from.version) {
            metal::release(sky);  // frames in flight keep theirs
            sky = metal::texture(from.width, from.height, 1);
            metal::upload(sky, 0, from.width, from.height, from.pixels);
            skyVersion = from.version;
        }
        const float *eye = s.uniforms.eye;
        for (int j=0; j<3; ++j) {
            double e = world.m[3][j];
            for (int i=0; i<3; ++i) {
                water.axes[i][j] = world.m[i][j];
                e += double(eye[i]) * world.m[i][j];
            }
            water.eye[j] = float(e);
            water.sun[j] = from.sun[j];
            water.sunColor[j] = from.sunColor[j];
        }
        water.eye[3] = from.seconds;
        s.water = &water;
        s.sky = sky;
    }

    mafia::Spots spots;
    float layer = 0;  // the last draw's
    HRESULT draw(D3DPRIMITIVETYPE type, UINT prims, const void *verts, unsigned strideBytes,
                 const uint16_t *idx, size_t limit) {
        if (!prims) return S_OK;
        if (!verts || !strideBytes || type < 1 || type > 6) return D3DERR_INVALIDCALL;
        auto count = vertexCount(type, prims);
        if (type == D3DPT_TRIANGLEFAN) {
            fan.resize(prims*3);
            for (unsigned i=0; i<prims; ++i) {
                fan[3*i] = idx ? idx[0] : 0;
                fan[3*i+1] = idx ? idx[i+1] : i+1;
                fan[3*i+2] = idx ? idx[i+2] : i+2;
            }
            idx = fan.data();
            count = fan.size();
            type = D3DPT_TRIANGLELIST;
        }
        unsigned first = 0, end = count;
        if (idx) {
            auto bounds = std::minmax_element(idx, idx + count);
            first = *bounds.first;
            end = *bounds.second + 1;
        }
        if (end > limit || !viewport.Width || !viewport.Height) return D3DERR_INVALIDCALL;
        auto r = state.rs;
        auto fvf = state.fvf;
        metal::State s = {};
        auto &u = s.uniforms;
        eyeTransform(world, view, projection, u.eye, u.transform);
        const float indoors = asFloat(r[D3DRS_INDOORS]);
        u.eye[3] = indoors >= 2 ? .3f + .3f * (3 - indoors) : indoors >= 1 ? .2f : indoors > 0 ? .3f + .3f * (1 - indoors) : 1;
        u.viewport[0] = viewport.X;
        u.viewport[1] = viewport.Y;
        u.viewport[2] = viewport.Width;
        u.viewport[3] = viewport.Height;
        s.zmin = viewport.MinZ;
        s.zmax = viewport.MaxZ;
        u.stride = strideBytes/4;
        u.first = first;
        u.screen = (fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW;
        unsigned offset = u.screen ? 4 : 3;
        if (fvf & D3DFVF_NORMAL) offset += 3;
        if (fvf & D3DFVF_DIFFUSE) u.color = offset++;
        if (fvf & D3DFVF_SPECULAR) u.specular = offset++;
        u.uv = offset;
        u.pairs = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
        if (offset + 2*u.pairs > u.stride) return D3DERR_INVALIDCALL;
        u.factor = r[D3DRS_TEXTUREFACTOR];
        for (int i=0; i<2; ++i) {
            auto t = state.stage[i];
            u.stage[i] = {t[D3DTSS_COLOROP], t[D3DTSS_COLORARG1], t[D3DTSS_COLORARG2],
                t[D3DTSS_ALPHAOP], t[D3DTSS_ALPHAARG1], t[D3DTSS_ALPHAARG2],
                t[D3DTSS_TEXCOORDINDEX], asFloat(t[D3DTSS_MIPMAPLODBIAS])};
            if (t[D3DTSS_COLOROP] > D3DTOP_DISABLE) s.textures[i] = prepare(textures[i]);
            s.samplers[i] = (t[D3DTSS_ADDRESSU] == D3DTADDRESS_CLAMP) |
                ((t[D3DTSS_ADDRESSV] == D3DTADDRESS_CLAMP) << 1) |
                ((t[D3DTSS_MINFILTER] == D3DTEXF_LINEAR) << 2) |
                ((t[D3DTSS_MAGFILTER] == D3DTEXF_LINEAR) << 3) | (t[D3DTSS_MIPFILTER] << 4);
        }
        if (r[D3DRS_ALPHATESTENABLE]) u.alphaTest = r[D3DRS_ALPHAFUNC];
        u.alphaRef = r[D3DRS_ALPHAREF] & 255;
        if (r[D3DRS_FOGENABLE]) u.fog = r[D3DRS_FOGTABLEMODE] ? r[D3DRS_FOGTABLEMODE] : 4;
        u.fogColor = r[D3DRS_FOGCOLOR];
        u.fogStart = asFloat(r[D3DRS_FOGSTART]);
        u.fogEnd = asFloat(r[D3DRS_FOGEND]);
        u.density = asFloat(r[D3DRS_FOGDENSITY]);
        if (r[D3DRS_ALPHABLENDENABLE]) {
            s.srcBlend = r[D3DRS_SRCBLEND];
            s.dstBlend = r[D3DRS_DESTBLEND];
            if (r[D3DRS_SUNSHADE]) s.srcBlend = metal::SunShade;
        }
        s.depthTest = r[D3DRS_ZENABLE] ? r[D3DRS_ZFUNC] : DWORD(D3DCMP_ALWAYS);
        s.depthWrite = r[D3DRS_ZENABLE] && r[D3DRS_ZWRITEENABLE];
        s.cull = r[D3DRS_CULLMODE];
        s.bias = r[D3DRS_ZBIAS];
        // What's blended goes over what isn't. A pass that tests for equal depth meets its object's previous one's.
        if (s.depthTest != D3DCMP_EQUAL) layer = r[D3DRS_ALPHABLENDENABLE] ? 16 : layerOf(world, r[D3DRS_OBJECT_PART]);
        s.layer = layer;
        s.wireframe = r[D3DRS_FILLMODE] == D3DFILL_WIREFRAME;
        if (r[D3DRS_WATER] && !u.screen && type == D3DPT_TRIANGLELIST &&
            level(world, static_cast<const BYTE *>(verts), strideBytes, idx, count)) addWater(s);
        else if ((r[D3DRS_SPOTS] || r[D3DRS_CAR]) && !u.screen) {
            if (r[D3DRS_CAR]) {
                addWater(s);
                water.sunColor[3] = mafia::carSky;
                s.car = true;
            }
            if (r[D3DRS_SPOTS]) spots = mafia::spots;
            else spots.spots[0].on = 0;
            for (auto &spot : spots.spots) {
                if (!spot.on) break;
                for (int j=0; j<3; ++j) spot.pos[j] -= u.eye[j];
            }
            s.spots = &spots;
            s.normals = mafia::spotNormals + 3*first;
        }
        metal::draw(s, metal::Primitive(type-1), static_cast<const BYTE *>(verts) + first*strideBytes,
                    end-first, idx, count);
        return S_OK;
    }
};

IDirect3DDevice8::IDirect3DDevice8() : ctx(new Context) {}
IDirect3DDevice8::~IDirect3DDevice8() { delete ctx; }
HRESULT IDirect3DDevice8::SetRenderState(D3DRENDERSTATETYPE key, DWORD value) {
    if (key >= 256) return D3DERR_INVALIDCALL;
    ctx->set(ctx->state.rs[key], value);
    return S_OK;
}
HRESULT IDirect3DDevice8::GetRenderState(D3DRENDERSTATETYPE key, DWORD *out) {
    if (key >= 256) return D3DERR_INVALIDCALL;
    *out = ctx->state.rs[key];
    return S_OK;
}
HRESULT IDirect3DDevice8::SetTextureStageState(DWORD i, D3DTEXTURESTAGESTATETYPE key, DWORD value) {
    if (i >= 2 || key >= 32) return D3DERR_INVALIDCALL;
    ctx->set(ctx->state.stage[i][key], value);
    return S_OK;
}
HRESULT IDirect3DDevice8::SetTexture(DWORD i, IDirect3DTexture8 *t) {
    if (i >= 2) return D3DERR_INVALIDCALL;
    bindResource(ctx->textures[i], t);
    return S_OK;
}
HRESULT IDirect3DDevice8::SetTransform(D3DTRANSFORMSTATETYPE type, const D3DMATRIX *m) {
    switch (type) {
        case D3DTS_WORLD: ctx->world = *m; break;
        case D3DTS_VIEW: ctx->view = *m; break;
        case D3DTS_PROJECTION: ctx->projection = *m; break;
        default: return D3DERR_INVALIDCALL;
    }
    return S_OK;
}
HRESULT IDirect3DDevice8::SetViewport(const D3DVIEWPORT8 *v) { ctx->viewport = *v; return S_OK; }
HRESULT IDirect3DDevice8::SetStreamSource(UINT n, IDirect3DVertexBuffer8 *v, UINT stride) {
    if (n) return D3DERR_INVALIDCALL;
    bindResource(ctx->vb, v);
    ctx->stride = stride;
    return S_OK;
}
HRESULT IDirect3DDevice8::SetIndices(IDirect3DIndexBuffer8 *ib, UINT base) {
    bindResource(ctx->ib, ib);
    ctx->base = base;
    return S_OK;
}
HRESULT IDirect3DDevice8::SetVertexShader(DWORD fvf) { ctx->set(ctx->state.fvf, fvf); return S_OK; }
HRESULT IDirect3DDevice8::CreateVertexShader(const DWORD *decl, const DWORD *code, DWORD *out, DWORD) {
    if (code || decl[0] != D3DVSD_STREAM(0) ||
        decl[1] != D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3)) return D3DERR_INVALIDCALL;
    *out = D3DFVF_XYZ;
    if (decl[2] != D3DVSD_END()) {
        *out |= D3DFVF_DIFFUSE | (decl[4] == D3DVSD_END() ? D3DFVF_TEX1 : D3DFVF_TEX2);
    }
    return S_OK;
}
HRESULT IDirect3DDevice8::CreateTexture(UINT w, UINT h, UINT levels, DWORD, D3DFORMAT format,
                                        D3DPOOL pool, IDirect3DTexture8 **out) {
    if (!w || !h || !pixelSize(format)) return D3DERR_INVALIDCALL;
    auto t = new IDirect3DTexture8;
    for (;;) {
        auto s = new IDirect3DSurface8(w, h, format);
        s->desc.Pool = pool;
        t->levels.push_back(s);
        if (t->levels.size() == levels || (w == 1 && h == 1)) break;
        w = std::max(1u, w/2);
        h = std::max(1u, h/2);
    }
    *out = t;
    return S_OK;
}
HRESULT IDirect3DDevice8::CreateImageSurface(UINT w, UINT h, D3DFORMAT format, IDirect3DSurface8 **out) {
    if (!pixelSize(format)) return D3DERR_INVALIDCALL;
    *out = new IDirect3DSurface8(w, h, format);
    return S_OK;
}
HRESULT IDirect3DDevice8::CreateVertexBuffer(UINT size, DWORD, DWORD fvf, D3DPOOL, IDirect3DVertexBuffer8 **out) {
    *out = new IDirect3DVertexBuffer8;
    (*out)->bytes.resize(size);
    (*out)->fvf = fvf;
    return S_OK;
}
HRESULT IDirect3DDevice8::CreateIndexBuffer(UINT size, DWORD, D3DFORMAT format, D3DPOOL, IDirect3DIndexBuffer8 **out) {
    if (format != D3DFMT_INDEX16) return D3DERR_INVALIDCALL;
    *out = new IDirect3DIndexBuffer8;
    (*out)->bytes.resize(size);
    return S_OK;
}
HRESULT IDirect3DDevice8::ProcessVertices(UINT src, UINT dst, UINT count, IDirect3DVertexBuffer8 *out, DWORD) {
    auto m = ctx->transform();
    auto v = ctx->viewport;
    auto f = out->fvf;
    unsigned stride = 16 + 4*bool(f & D3DFVF_DIFFUSE) + 4*bool(f & D3DFVF_SPECULAR) +
                      8*((f & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    if (!ctx->vb || (size_t(src)+count)*ctx->stride > ctx->vb->bytes.size() ||
        (size_t(dst)+count)*stride > out->bytes.size()) return D3DERR_INVALIDCALL;
    for (unsigned i=0; i<count; ++i) {
        auto p = reinterpret_cast<const float *>(ctx->vb->bytes.data() + (src+i)*ctx->stride);
        auto q = reinterpret_cast<float *>(out->bytes.data() + (dst+i)*stride);
        for (int j=0; j<4; ++j)
            q[j] = p[0]*m.m[0][j] + p[1]*m.m[1][j] + p[2]*m.m[2][j] + m.m[3][j];
        q[3] = q[3] ? 1/q[3] : 1;
        q[0] = v.X + (1 + q[0]*q[3])*v.Width*0.5f;
        q[1] = v.Y + (1 - q[1]*q[3])*v.Height*0.5f;
        q[2] = v.MinZ + q[2]*q[3]*(v.MaxZ-v.MinZ);
    }
    return S_OK;
}
HRESULT IDirect3DDevice8::DrawPrimitive(D3DPRIMITIVETYPE t, UINT first, UINT n) {
    if (!ctx->vb || !ctx->stride || first > ctx->vb->bytes.size()/ctx->stride) return D3DERR_INVALIDCALL;
    auto &b = ctx->vb->bytes;
    return ctx->draw(t, n, b.data()+first*ctx->stride, ctx->stride, nullptr, b.size()/ctx->stride-first);
}
HRESULT IDirect3DDevice8::DrawPrimitiveUP(D3DPRIMITIVETYPE t, UINT n, const void *p, UINT stride) {
    return ctx->draw(t, n, p, stride, nullptr, vertexCount(t, n));
}
HRESULT IDirect3DDevice8::DrawIndexedPrimitive(D3DPRIMITIVETYPE t, UINT, UINT, UINT start, UINT n) {
    if (!ctx->vb || !ctx->ib || !ctx->stride || ctx->base > ctx->vb->bytes.size()/ctx->stride ||
        size_t(start)+vertexCount(t, n) > ctx->ib->bytes.size()/2) return D3DERR_INVALIDCALL;
    auto &b = ctx->vb->bytes;
    auto idx = reinterpret_cast<const uint16_t *>(ctx->ib->bytes.data()) + start;
    return ctx->draw(t, n, b.data()+ctx->base*ctx->stride, ctx->stride, idx, b.size()/ctx->stride-ctx->base);
}
HRESULT IDirect3DDevice8::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE t, UINT first, UINT count, UINT n,
    const void *idx, D3DFORMAT fmt, const void *p, UINT stride) {
    if (fmt != D3DFMT_INDEX16) return D3DERR_INVALIDCALL;
    return ctx->draw(t, n, p, stride, static_cast<const uint16_t *>(idx), size_t(first)+count);
}
HRESULT IDirect3DDevice8::BeginStateBlock() { ctx->block.clear(); ctx->recording = true; return S_OK; }
HRESULT IDirect3DDevice8::EndStateBlock(DWORD *out) { ctx->recording = false; *out = 1; return S_OK; }
HRESULT IDirect3DDevice8::ApplyStateBlock(DWORD) {
    for (const auto &entry : ctx->block) *entry.slot = entry.value;
    return S_OK;
}
HRESULT IDirect3DDevice8::DeleteStateBlock(DWORD) { return S_OK; }
void IDirect3DDevice8::SunRays(const float sun[3], const float light[3], const float color[3], float strength,
                               const mafia::SunMap &map) {
    const auto &view = ctx->view.m, &projection = ctx->projection.m;
    const auto &v = ctx->viewport;
    metal::Sun s = {{float(v.X), float(v.Y), float(v.Width), float(v.Height)},
                    {projection[0][0], projection[1][1]}, {-projection[3][2], projection[2][2] - 1}};
    auto seen = [&](const float from[3], float to[4]) {
        float length = 0;
        for (int j=0; j<3; ++j) {
            for (int i=0; i<3; ++i) to[j] += from[i] * view[i][j];
            length += to[j] * to[j];
        }
        if (length > 0)
            for (int j=0; j<3; ++j) to[j] /= std::sqrt(length);
        return length > 0;
    };
    if (!seen(sun, s.sun)) return;
    s.light[3] = seen(light, s.light);
    std::copy_n(color, 3, s.color);
    s.sun[3] = strength;
    if (map.on) {
        const float *axes[] = {map.across, map.down, map.towards};
        const float scale[] = {.5f / map.reach, .5f / map.reach, .5f / map.deep};
        for (int k=0; k<3; ++k) {
            double from = .5;
            for (int j=0; j<3; ++j) {
                double axis = 0, middle = view[3][j];
                for (int i=0; i<3; ++i) {
                    axis += double(axes[k][i]) * view[i][j];
                    middle += double(map.middle[i]) * view[i][j];
                }
                s.toMap[k][j] = float(axis * scale[k]);
                from -= axis * middle * scale[k];
            }
            s.toMap[k][3] = float(from);
        }
        s.mapped[0] = 1;
        s.mapped[1] = 2 * map.reach / metal::sunMapSize();
        s.mapped[2] = 2 * map.deep;
        s.mapped[3] = 2 * map.reach;
    }
    if (map.fresh) {
        std::vector<metal::SunPart> parts;
        std::vector<metal::SunVertex> vertices;
        for (const auto &p : map.parts) {
            if (p.vertices.empty()) continue;
            parts.push_back({p.texture ? prepare(p.texture) : nullptr, unsigned(vertices.size()), unsigned(p.vertices.size())});
            for (const auto &v : p.vertices)
                vertices.push_back({{v.pos[0] / map.reach, -v.pos[1] / map.reach, .5f + .5f * v.pos[2] / map.deep},
                                    {v.uv[0], v.uv[1]}});
        }
        metal::sunMap(vertices.data(), vertices.size(), parts.data(), parts.size());
    }
    metal::sunRays(s);
}
HRESULT IDirect3DDevice8::BeginScene() { return S_OK; }
HRESULT IDirect3DDevice8::EndScene() { return S_OK; }
HRESULT IDirect3DDevice8::Clear(DWORD, const D3DRECT *, DWORD flags, D3DCOLOR color, float z, DWORD) {
    metal::clear(flags & D3DCLEAR_TARGET, color, flags & D3DCLEAR_ZBUFFER, z);
    return S_OK;
}
HRESULT IDirect3DDevice8::Present(const RECT *, const RECT *, HWND, const void *) {
    metal::present();
    mafia::framePresented();
    return S_OK;
}
HRESULT IDirect3DDevice8::CopyRects(IDirect3DSurface8 *src, const RECT *rects, UINT n,
                                    IDirect3DSurface8 *dst, const POINT *points) {
    if (src->desc.Format != dst->desc.Format) return D3DERR_INVALIDCALL;
    int size = pixelSize(src->desc.Format);
    RECT whole = {0, 0, int(src->desc.Width), int(src->desc.Height)};
    for (UINT i=0; i<std::max(1u, n); ++i) {
        RECT r = rects ? rects[i] : whole;
        POINT p = points ? points[i] : POINT{r.left, r.top};
        int w = r.right-r.left, h = r.bottom-r.top;
        if (!inside(r, src->desc) || !inside({p.x, p.y, p.x+w, p.y+h}, dst->desc)) return D3DERR_INVALIDCALL;
        for (int row=0; row<h; ++row)
            memcpy(dst->bytes.data() + (p.y+row)*dst->pitch + p.x*size,
                   src->bytes.data() + (r.top+row)*src->pitch + r.left*size, w*size);
    }
    dst->dirty = true;
    return S_OK;
}
HRESULT IDirect3DDevice8::UpdateTexture(IDirect3DTexture8 *src, IDirect3DTexture8 *dst) {
    for (auto d : dst->levels)
        for (auto s : src->levels)
            if (s->desc.Width == d->desc.Width && s->desc.Height == d->desc.Height) {
                if (FAILED(CopyRects(s, nullptr, 0, d, nullptr))) return D3DERR_INVALIDCALL;
                break;
            }
    return S_OK;
}
HRESULT IDirect3DDevice8::GetRenderTarget(IDirect3DSurface8 **out) {
    *out = new IDirect3DSurface8(metal::width(), metal::height(), D3DFMT_X8R8G8B8);
    metal::readback((*out)->bytes.data());
    return S_OK;
}
HRESULT IDirect3DDevice8::GetDepthStencilSurface(IDirect3DSurface8 **out) {
    *out = new IDirect3DSurface8(metal::width(), metal::height(), D3DFMT_D16_LOCKABLE);
    metal::readDepth(reinterpret_cast<uint16_t *>((*out)->bytes.data()));
    return S_OK;
}
void IDirect3DDevice8::GetGammaRamp(D3DGAMMARAMP *ramp) { *ramp = ctx->ramp; }
void IDirect3DDevice8::SetGammaRamp(DWORD, const D3DGAMMARAMP *r) {
    ctx->ramp = *r;
    metal::gamma(r->red, r->green, r->blue);
}
