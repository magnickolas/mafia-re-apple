// The DirectSound driver, at 0x1007b690-0x1007c29e in the original. The PS2 build names the file and its functions;
// InitEAX and the EAX and DirectSound 8 code are PC only.
// The file ends with the dynamic initializer of a zero S_vector at 0x101c62d0 (0x1007c280). Every engine file has
// one, from a header (I3d_math.h's ZeroSVector; PS2's files construct a zero vector and an identity quaternion at the
// start of each __sinit). /YX puts it at the file's end, or mid-file in the long files (see tools/autopch.py).
#include "ISound/ISound.h"
#include "I3D/I3D.h"
#include "ISound/eax.h"

// DirectSound's voice manager property set (DSPROPSETID_VoiceManager; the DirectX 8 SDKs' headers don't declare it).
// Nothing reads it: the original has these 16 bytes of initialized data ahead of the file's first literal, so it is
// a global of the file's own, neither const nor static. The file is a guess: IS_3Dsound.cpp, which has no
// initialized data of its own, would give the same bytes.
// GLOBAL: LS3DF 0x100ab35c
// GLOBAL: LS3DF11 0x100a847c
GUID DSPROPSETID_VoiceManager = { 0x62a69bae, 0xdf9d, 0x11d1, { 0x99, 0xa6, 0x00, 0xc0, 0x4f, 0xc9, 0x9d, 0x46 } };

// Zero-initialized globals follow the ones VC6's hash places (the zero vector), in declaration order

// GLOBAL: LS3DF 0x101c62dc
// GLOBAL: LS3DF11 0x101c33dc
bool ISndIsInit = false;

// GLOBAL: LS3DF 0x101c62e0
// GLOBAL: LS3DF11 0x101c33e0
int MaxHWChannels = 0;

// FUNCTION: LS3DF 0x1007b690
// FUNCTION: LS3DF11 0x100784d0
ISND_driver::ISND_driver()
{
    ref = 1;
    lpDS8 = NULL;
    eax_property_set = NULL;
    ds_property = NULL;
    module = NULL;
    get_function_table = 0;
    streams = NULL;
    lpDSP = NULL;
    ds_listener8 = NULL;
    volume = 0.0f;
    create_flags = 0;
    hwnd = NULL;
    num_playing = 0;
    max_playing = 0;
}

// FUNCTION: LS3DF 0x1007b6e0
// FUNCTION: LS3DF11 0x10078520
ISND_driver::~ISND_driver()
{
    if (ISndIsInit)
        dbgPrintf("!! ISND was initialised, but not closed");
}

// FUNCTION: LS3DF 0x1007b730
// FUNCTION: LS3DF11 0x10078570
bool ISND_driver::IsInit() const
{
    return ISndIsInit;
}

// FUNCTION: LS3DF 0x1007b740
// FUNCTION: LS3DF11 0x10078580
void ISND_driver::Close()
{
    if (sources.size() > 0) {
        dbgPrintf("Unreleased sound sources: %i", sources.size());
        for (int i = 0; i < sources.size(); i++)
            dbgPrintf("\t\t%s", sources[i]->GetFileName());
    }
    if (lpDS8) {
        if (streams) {
            delete streams;
            streams = NULL;
        }
        if (ds_listener8) {
            ds_listener8->Release();
            ds_listener8 = NULL;
        }
        if (ds_property) {
            ds_property->Release();
            ds_property = NULL;
        }
        if (lpDSP) {
            lpDSP->Release();
            lpDSP = NULL;
        }
        lpDS8->Release();
        lpDS8 = NULL;
    }
    ISndIsInit = false;
}

// FUNCTION: LS3DF 0x1007b810
// FUNCTION: LS3DF11 0x10078650
LS3D_RESULT ISND_driver::InitBuffer(int mix_freq, int num_chan, int bps)
{
    WAVEFORMATEX format;
    memset(&format, 0, sizeof(format));
    format.wBitsPerSample = bps;
    format.nChannels = num_chan;
    format.nSamplesPerSec = mix_freq;
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.cbSize = 0;
    format.nBlockAlign = format.wBitsPerSample / 8 * format.nChannels;
    format.nAvgBytesPerSec = format.nBlockAlign * format.nSamplesPerSec;
    return I3DERR_UNSUPPORTED;
}

// FUNCTION: LS3DF 0x1007b8a0
// FUNCTION: LS3DF11 0x100786e0
LS3D_RESULT ISND_driver::SetVolume(float vol)
{
    if (ISndIsInit && !IsAbsMrgZero(vol - volume)) {
        // windows.h's macros: VC6 threads their repeated arguments, which puts the 1.0 before the 0.0 block
        volume = max(min(vol, 1.0f), 0.0f);
        for (int i = pI3DDriver->GetSounds().size(); i--; ) {
            I3D_sound *sound = pI3DDriver->GetSounds()[i];
            if (sound->IsPlaying(false))
                sound->snd_flags |= SOUNDF_VOLUME;
        }
    }
    return I3D_OK;
}

// Its marker is in ISound.h, by name: the linker folds it
LS3D_RESULT ISND_driver::GetCaps(uint *const caps) const
{
    return I3D_OK;
}

// FUNCTION: LS3DF 0x1007b960
// FUNCTION: LS3DF11 0x10078790
ISND_source *ISND_driver::CreateSource()
{
    return new ISND_source;
}

// FUNCTION: LS3DF 0x1007b9c0
// FUNCTION: LS3DF11 0x100787f0
LS3D_RESULT ISND_driver::CreateSource(ISND_source **source)
{
    if (!source)
        return I3DERR_INVALIDPARAMS;
    *source = CreateSource();
    return *source ? I3D_OK : I3DERR_OUTOFMEM;
}

// FUNCTION: LS3DF 0x1007ba00
// FUNCTION: LS3DF11 0x10078830
ISND_sound *ISND_driver::CreateSound()
{
    return new ISND_sound;
}

// FUNCTION: LS3DF 0x1007ba60
// FUNCTION: LS3DF11 0x10078890
LS3D_RESULT ISND_driver::CreateSound(ISND_sound **sound)
{
    if (!sound)
        return I3DERR_INVALIDPARAMS;
    *sound = CreateSound();
    return *sound ? I3D_OK : I3DERR_OUTOFMEM;
}

// FUNCTION: LS3DF 0x1007baa0
// FUNCTION: LS3DF11 0x100788d0
ISND_3Dsound *ISND_driver::Create3DSound()
{
    return new ISND_3Dsound;
}

// FUNCTION: LS3DF 0x1007bb00
// FUNCTION: LS3DF11 0x10078930
LS3D_RESULT ISND_driver::Create3DSound(ISND_3Dsound **sound)
{
    if (!sound)
        return I3DERR_INVALIDPARAMS;
    *sound = Create3DSound();
    return *sound ? I3D_OK : I3DERR_OUTOFMEM;
}

// FUNCTION: LS3DF 0x1007bb40
// FUNCTION: LS3DF11 0x10078970
ISND_3Dlistener *ISND_driver::CreateListener()
{
    ISND_3Dlistener *listener = new ISND_3Dlistener;
    if (!listener)
        return NULL;
    if (ds_listener8)
        ds_listener8->GetAllParameters(&listener->ds_data);
    return listener;
}

// FUNCTION: LS3DF 0x1007bbd0
// FUNCTION: LS3DF11 0x10078a00
LS3D_RESULT ISND_driver::CreateListener(ISND_3Dlistener **listener)
{
    if (!listener)
        return I3DERR_INVALIDPARAMS;
    *listener = CreateListener();
    return *listener ? I3D_OK : I3DERR_OUTOFMEM;
}

// Gets the IKsPropertySet of a small hardware 3D buffer and checks for EAX 3.0. When ds_property already exists, the
// original releases the two buffer pointers without having set them.
// FUNCTION: LS3DF 0x1007bc10
// FUNCTION: LS3DF11 0x10078a40
bool ISND_driver::InitDSound(void *, int, int, int, uint flags)
{
    create_flags = flags | ISNDINIT_NOHWCHANNELS;
    min_freq = 100;
    max_freq = 200000;
    lpDS8 = new IDirectSound8;
    if (!lpDS8->start()) {
        lpDS8->Release();
        lpDS8 = NULL;
        return false;
    }
    ds_listener8 = new IDirectSound3DListener;
    // OpenAL Soft's EAX reverb stands in for EAX 3.0's listener, unless the settings turn EAX off. It starts as the
    // Windows path below leaves it: the generic preset with the room effect off, until a sector sets its own.
    if (!(flags & ISNDINIT_NOEAX) && lpDS8->HasReverb()) {
        create_flags |= ISNDINIT_EAX30;
        EAXLISTENERPROPERTIES props;
        props.ulEnvironment = EAX_ENVIRONMENT_UNDEFINED;
        props.ulFlags = EAXLISTENERFLAGS_DEFAULT;
        props.flEnvironmentSize = EAXLISTENER_DEFAULTENVIRONMENTSIZE;
        props.lRoomLF = 0;
        props.lRoomHF = -100;
        props.flDecayTime = 1.49f;
        props.flDecayHFRatio = 0.83f;
        props.lReflections = -2602;
        props.flReflectionsDelay = 0.007f;
        props.lReverb = 200;
        props.flReverbDelay = 0.011f;
        props.flEnvironmentDiffusion = 1.0f;
        props.flDecayLFRatio = 1.0f;
        props.lRoom = EAXLISTENER_MINROOM;
        props.flEchoTime = 0.25f;
        props.flEchoDepth = 0.0f;
        props.flModulationTime = 0.25f;
        props.flModulationDepth = 0.0f;
        props.flRoomRolloffFactor = 0.0f;
        props.flAirAbsorptionHF = -5.0f;
        props.flHFReference = 5000.0f;
        props.flLFReference = 250.0f;
        props.vReflectionsPan.x = props.vReflectionsPan.y = props.vReflectionsPan.z = 0.0f;
        props.vReverbPan.x = props.vReverbPan.y = props.vReverbPan.z = 0.0f;
        lpDS8->SetReverb(&props);
    } else
        create_flags |= ISNDINIT_NOEAX;
    return true;
}

// FUNCTION: LS3DF 0x1007c1f0
// FUNCTION: LS3DF11 0x10079020
LS3D_RESULT ISND_driver::Init(void *hwnd, int mix_freq, int num_chan, int bps, uint flags)
{
    if (!InitDSound(hwnd, mix_freq, num_chan, bps, flags))
        return I3DERR_GENERIC;
    this->hwnd = hwnd;
    ISndIsInit = true;
    volume = 1.0f;
    return I3D_OK;
}

// FUNCTION: LS3DF 0x1007c240
// FUNCTION: LS3DF11 0x10079070
LS3D_RESULT ISND_driver::Init(ISND_INIT *init)
{
    if (!init)
        return I3DERR_INVALIDPARAMS;
    return Init(init->hwnd, init->mix_frequency, init->num_channels, init->bits_per_second, init->flags);
}
