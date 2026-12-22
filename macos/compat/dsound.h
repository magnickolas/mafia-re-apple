#pragma once
#include <windows.h>
#include <d3d8types.h>
struct IDirectSound8;
struct IDirectSoundBuffer;
struct IDirectSoundBuffer8;
struct IDirectSound3DBuffer;
struct IDirectSound3DListener;
struct IKsPropertySet;
struct DS3DLISTENER {
    DWORD dwSize;
    D3DVECTOR vPosition, vVelocity, vOrientFront, vOrientTop;
    float flDistanceFactor, flRolloffFactor, flDopplerFactor;
};

#include <mmsystem.h>
#include <memory>
#include <vector>

// IDs are used only for the two local QueryInterface calls, never with COM.
enum SoundInterface { IID_IDirectSoundBuffer8, IID_IDirectSound3DBuffer };
constexpr DWORD DS3D_IMMEDIATE = 0, DS3DMODE_NORMAL = 0, DS3DMODE_DISABLE = 2;
constexpr DWORD DSBCAPS_CTRL3D = 16, DSBCAPS_CTRLFREQUENCY = 32, DSBCAPS_CTRLVOLUME = 128,
    DSBCAPS_LOCDEFER = 0x40000, DSBCAPS_LOCSOFTWARE = 8, DSBLOCK_ENTIREBUFFER = 2;
constexpr DWORD DSBPLAY_LOOPING = 1, DSBPLAY_LOCSOFTWARE = 4, DSBPLAY_TERMINATEBY_TIME = 8,
    DSBPLAY_TERMINATEBY_PRIORITY = 32, DSBSTATUS_PLAYING = 1;
constexpr int DSBVOLUME_MIN = -10000, DSBVOLUME_MAX = 0, DSBPAN_CENTER = 0, DSBPAN_LEFT = -10000, DSBPAN_RIGHT = 10000;
constexpr GUID DS3DALG_NO_VIRTUALIZATION = {};
struct DSBUFFERDESC {
    DWORD dwSize, dwFlags, dwBufferBytes;
    WAVEFORMATEX *lpwfxFormat;
    GUID guid3DAlgorithm;
};

// The samples, shared by a buffer and its duplicates, with the OpenAL buffer they are uploaded to (sound.cpp)
struct SoundData;
struct IDirectSoundBuffer {
    unsigned refs = 1;
    WAVEFORMATEX format = {};
    std::shared_ptr<SoundData> data;
    unsigned source = 0;                // the OpenAL source, made at the first Play
    DWORD offset = 0;                   // the position to start from while there is no source
    bool looping = false, spatial = false, positional = false;
    float gain = 1, pan = 0, frequency = 0, minDistance = 1, maxDistance = 1e6f;
    float inner = 360, outer = 360, outside = 1;
    D3DVECTOR position = {}, direction = {}, velocity = {};

    virtual ~IDirectSoundBuffer() = default;
    HRESULT QueryInterface(SoundInterface, void **);
    ULONG AddRef() { return ++refs; }
    ULONG Release();
    HRESULT Lock(DWORD, DWORD, void **, DWORD *, void **, DWORD *, DWORD);
    HRESULT Unlock(void *, DWORD, void *, DWORD);
    HRESULT Play(DWORD, DWORD, DWORD);
    HRESULT Stop();
    HRESULT GetStatus(DWORD *);
    HRESULT GetCurrentPosition(DWORD *, DWORD *);
    HRESULT SetCurrentPosition(DWORD);
    HRESULT SetFrequency(DWORD);
    HRESULT SetPan(LONG);
    HRESULT SetVolume(LONG);
};
struct IDirectSoundBuffer8 : IDirectSoundBuffer {};
struct IDirectSound3DBuffer : IDirectSoundBuffer8 {
    HRESULT SetPosition(float, float, float, DWORD);
    HRESULT SetVelocity(float, float, float, DWORD);
    HRESULT SetConeOrientation(float, float, float, DWORD);
    HRESULT SetMinDistance(float, DWORD);
    HRESULT SetMaxDistance(float, DWORD);
    HRESULT SetConeAngles(DWORD, DWORD, DWORD);
    HRESULT SetConeOutsideVolume(LONG, DWORD);
    HRESULT SetMode(DWORD, DWORD);
};
struct IDirectSound3DListener {
    HRESULT SetAllParameters(const DS3DLISTENER *, DWORD);
    HRESULT GetAllParameters(DS3DLISTENER *);
    HRESULT CommitDeferredSettings() { return S_OK; }
    void Release() { delete this; }
};
struct IDirectSound8 {
    bool start();
    // EAX 3.0's listener properties (EAXLISTENERPROPERTIES), played through OpenAL Soft's EAX reverb
    bool HasReverb();
    void SetReverb(const void *eax_listener);
    void GetReverb(void *eax_listener);
    void Release();
    HRESULT CreateSoundBuffer(const DSBUFFERDESC *, IDirectSoundBuffer **, void *);
    HRESULT DuplicateSoundBuffer(IDirectSoundBuffer *, IDirectSoundBuffer **);
};
