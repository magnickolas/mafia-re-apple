#pragma once
#include <windows.h>
#include <d3d8types.h>
#include <d3d8caps.h>
#include <vector>

// The subset used by LS3D. Vertex and index data are CPU-visible because
// this engine also clips and transforms vertices on the CPU.
constexpr HRESULT D3D_OK = S_OK;
constexpr HRESULT D3DERR_INVALIDCALL = HRESULT(0x8876086c);
constexpr HRESULT D3DERR_DEVICELOST = HRESULT(0x88760868);
constexpr HRESULT D3DERR_DEVICENOTRESET = HRESULT(0x88760869);

struct D3DResource {
    ULONG refs = 1;
    virtual ~D3DResource() = default;
    ULONG AddRef() { return ++refs; }
    ULONG Release() {
        ULONG remaining = --refs;
        if (!remaining) delete this;
        return remaining;
    }
};
struct D3DBuffer : D3DResource {
    std::vector<BYTE> bytes;
    HRESULT Lock(UINT, UINT, BYTE **, DWORD);
    HRESULT Unlock() { return S_OK; }
};
struct IDirect3DIndexBuffer8 : D3DBuffer {};
struct IDirect3DVertexBuffer8 : D3DBuffer { DWORD fvf; };

struct IDirect3DSurface8 : D3DResource {
    D3DSURFACE_DESC desc = {};
    std::vector<BYTE> bytes;
    int pitch;
    bool dirty = true;
    IDirect3DSurface8(UINT, UINT, D3DFORMAT);
    HRESULT GetDesc(D3DSURFACE_DESC *out) { *out = desc; return S_OK; }
    HRESULT LockRect(D3DLOCKED_RECT *, const RECT *, DWORD);
    HRESULT UnlockRect();
};

// The port's own D3DTSS_TEXCOORDINDEX: the coordinates of a perspective projection from the origin along z, taken from the
// position at every pixel (fixed.metal)
constexpr DWORD TEXCOORD_PROJECTED = 2;
// The port's own render state: which of its object's face groups is drawn, 0 to 7 (layerOf in device.cpp)
constexpr D3DRENDERSTATETYPE D3DRS_OBJECT_PART = D3DRENDERSTATETYPE(255);
// Another: what is drawn has the texture of water, which moves if it lies flat (--water)
constexpr D3DRENDERSTATETYPE D3DRS_WATER = D3DRENDERSTATETYPE(254);
// Another: mafia::spots light what is drawn (g_steadyHeadlights)
constexpr D3DRENDERSTATETYPE D3DRS_SPOTS = D3DRENDERSTATETYPE(253);
// Another: what is drawn is a vehicle's paint or chrome, with mafia::spotNormals (--car-reflections)
constexpr D3DRENDERSTATETYPE D3DRS_CAR = D3DRENDERSTATETYPE(252);
// Another: what is drawn is a shadow, which is only noted for SunRays to lay on with the buildings' (--sun-rays)
constexpr D3DRENDERSTATETYPE D3DRS_SUNSHADE = D3DRENDERSTATETYPE(251);
// Another: how far what is drawn is out of the sun's reach, in a room or tunnel: 0 to 1, a float's bits (--sun-rays)
constexpr D3DRENDERSTATETYPE D3DRS_INDOORS = D3DRENDERSTATETYPE(250);

struct IDirect3DTexture8 : D3DResource {
    std::vector<IDirect3DSurface8 *> levels;
    void *native = nullptr;
    bool soft = false;  // sampled blurred, see soften in device.cpp
    ~IDirect3DTexture8();
    void setSoft();
    UINT GetLevelCount() const { return levels.size(); }
    HRESULT GetLevelDesc(UINT, D3DSURFACE_DESC *);
    HRESULT GetSurfaceLevel(UINT, IDirect3DSurface8 **);
    HRESULT LockRect(UINT, D3DLOCKED_RECT *, const RECT *, DWORD);
    HRESULT UnlockRect(UINT);
    HRESULT AddDirtyRect(const RECT *);
};
using IDirect3DBaseTexture8 = IDirect3DTexture8;

namespace mafia { struct SunMap; }
struct IDirect3DDevice8 : D3DResource {
    struct Context;
    Context *ctx;
    IDirect3DDevice8();
    ~IDirect3DDevice8();
    HRESULT SetRenderState(D3DRENDERSTATETYPE, DWORD);
    HRESULT GetRenderState(D3DRENDERSTATETYPE, DWORD *);
    HRESULT SetTextureStageState(DWORD, D3DTEXTURESTAGESTATETYPE, DWORD);
    HRESULT SetTexture(DWORD, IDirect3DTexture8 *);
    HRESULT SetTransform(D3DTRANSFORMSTATETYPE, const D3DMATRIX *);
    HRESULT SetViewport(const D3DVIEWPORT8 *);
    HRESULT SetStreamSource(UINT, IDirect3DVertexBuffer8 *, UINT);
    HRESULT SetIndices(IDirect3DIndexBuffer8 *, UINT);
    HRESULT SetVertexShader(DWORD);
    HRESULT CreateVertexShader(const DWORD *, const DWORD *, DWORD *, DWORD);
    HRESULT CreateTexture(UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture8 **);
    HRESULT CreateImageSurface(UINT, UINT, D3DFORMAT, IDirect3DSurface8 **);
    HRESULT CreateVertexBuffer(UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer8 **);
    HRESULT CreateIndexBuffer(UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer8 **);
    HRESULT ProcessVertices(UINT, UINT, UINT, IDirect3DVertexBuffer8 *, DWORD);
    HRESULT DrawPrimitive(D3DPRIMITIVETYPE, UINT, UINT);
    HRESULT DrawPrimitiveUP(D3DPRIMITIVETYPE, UINT, const void *, UINT);
    HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE, UINT, UINT, UINT, UINT);
    HRESULT DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE, UINT, UINT, UINT, const void *, D3DFORMAT, const void *, UINT);
    HRESULT BeginStateBlock();
    HRESULT EndStateBlock(DWORD *);
    HRESULT ApplyStateBlock(DWORD);
    HRESULT DeleteStateBlock(DWORD);
    HRESULT BeginScene();
    HRESULT EndScene();
    HRESULT Clear(DWORD, const D3DRECT *, DWORD, D3DCOLOR, float, DWORD);
    HRESULT Present(const RECT *, const RECT *, HWND, const void *);
    // Not Direct3D's: lays --sun-rays over what is drawn so far, seen with the current view and projection
    void SunRays(const float sun[3], const float light[3], const float color[3], float strength, const mafia::SunMap &);
    HRESULT CopyRects(IDirect3DSurface8 *, const RECT *, UINT, IDirect3DSurface8 *, const POINT *);
    HRESULT UpdateTexture(IDirect3DTexture8 *, IDirect3DTexture8 *);
    HRESULT GetRenderTarget(IDirect3DSurface8 **);
    HRESULT GetDepthStencilSurface(IDirect3DSurface8 **);
    void GetGammaRamp(D3DGAMMARAMP *);
    void SetGammaRamp(DWORD, const D3DGAMMARAMP *);
    HRESULT TestCooperativeLevel() { return D3D_OK; }
    UINT GetAvailableTextureMem() { return 512u << 20; }
    HRESULT ResourceManagerDiscardBytes(DWORD) { return D3D_OK; }
};
