// DirectSound 8 on OpenAL Soft. The engine's buffers are static: it writes a sound once through Lock and plays it, or
// its duplicates, many times. 3D buffers are positioned by OpenAL and sent to an EAX reverb, whose parameters the
// engine sets per sector through EAX 3.0's listener properties, as DSOAL does on Windows.
#define AL_ALEXT_PROTOTYPES
#include <dsound.h>
#include "ISound/eax.h"
#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alext.h>
#include <AL/efx.h>
#include <SDL3/SDL.h>
#include <TargetConditionals.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <set>

struct SoundData {
    std::vector<BYTE> pcm;
    ALuint buffer = 0;
    ~SoundData() { if (buffer) alDeleteBuffers(1, &buffer); }
};

namespace {
ALCdevice *device;
ALCcontext *context;
ALuint slot, reverb;                    // the auxiliary effect slot and its EAX reverb, 0 without EFX
EAXLISTENERPROPERTIES eax = {};
std::recursive_mutex gate;
std::set<IDirectSoundBuffer *> voices;
DS3DLISTENER listener = {sizeof(DS3DLISTENER), {}, {}, {0,0,1}, {0,1,0}, 1, 1, 1};

float amplitude(LONG mb) {
    return mb <= DSBVOLUME_MIN ? 0.0f : std::pow(10.0f, std::min(long(mb), 0L) / 2000.0f);
}
// DirectSound's space is left-handed, OpenAL's right-handed
void vector3(ALuint source, ALenum param, D3DVECTOR v) { alSource3f(source, param, v.x, v.y, -v.z); }

ALenum alFormat(const WAVEFORMATEX &f) {
    if (f.nChannels == 1) return f.wBitsPerSample == 8 ? AL_FORMAT_MONO8 : AL_FORMAT_MONO16;
    return f.wBitsPerSample == 8 ? AL_FORMAT_STEREO8 : AL_FORMAT_STEREO16;
}

// Everything but the play state, from the buffer's fields
void apply(IDirectSoundBuffer &b) {
    ALuint s = b.source;
    if (!s) return;
    alSourcef(s, AL_GAIN, b.gain);
    alSourcef(s, AL_PITCH, std::clamp(b.frequency / b.format.nSamplesPerSec, 0.01f, 8.0f));
    alSourcei(s, AL_LOOPING, b.looping);
    if (b.positional) {
        alSourcei(s, AL_SOURCE_RELATIVE, AL_FALSE);
        vector3(s, AL_POSITION, b.position);
        vector3(s, AL_VELOCITY, b.velocity);
        vector3(s, AL_DIRECTION, b.direction);
        alSourcef(s, AL_REFERENCE_DISTANCE, std::max(b.minDistance, 0.001f));
        alSourcef(s, AL_MAX_DISTANCE, std::max(b.maxDistance, b.minDistance));
        alSourcef(s, AL_ROLLOFF_FACTOR, listener.flRolloffFactor);
        alSourcef(s, AL_CONE_INNER_ANGLE, b.inner);
        alSourcef(s, AL_CONE_OUTER_ANGLE, b.outer);
        alSourcef(s, AL_CONE_OUTER_GAIN, b.outside);
        alSource3i(s, AL_AUXILIARY_SEND_FILTER, slot ? ALint(slot) : AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL);
    } else {
        // At the listener, panned, and dry: EAX processed only 3D buffers
        float pan = std::clamp(b.pan, -1.0f, 1.0f);
        alSourcei(s, AL_SOURCE_RELATIVE, AL_TRUE);
        alSource3f(s, AL_POSITION, pan, 0, -std::sqrt(1 - pan*pan));
        alSource3f(s, AL_VELOCITY, 0, 0, 0);
        alSource3f(s, AL_DIRECTION, 0, 0, 0);
        alSourcef(s, AL_ROLLOFF_FACTOR, 0);
        alSource3i(s, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL);
    }
}

// A source for the buffer, taking one from a stopped buffer when OpenAL has none left
bool attach(IDirectSoundBuffer &b) {
    if (b.source) return true;
    alGetError();
    alGenSources(1, &b.source);
    if (alGetError() != AL_NO_ERROR) {
        b.source = 0;
        for (auto *other : voices) {
            if (!other->source) continue;
            ALint state;
            alGetSourcei(other->source, AL_SOURCE_STATE, &state);
            if (state == AL_STOPPED || state == AL_INITIAL) {
                b.source = other->source;
                other->source = 0;
                alSourcei(b.source, AL_BUFFER, 0);
                break;
            }
        }
        if (!b.source) return false;
    }
    alSourcei(b.source, AL_BUFFER, b.data->buffer);
    apply(b);
    if (b.offset) alSourcei(b.source, AL_BYTE_OFFSET, b.offset);
    b.offset = 0;
    return true;
}

// iOS stops the output while the app is away: pause the device with it and start it again on return
bool SDLCALL lifecycle(void *, SDL_Event *e) {
    if (!device || !alcIsExtensionPresent(device, "ALC_SOFT_pause_device")) return true;
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND) alcDevicePauseSOFT(device);
    else if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND) alcDeviceResumeSOFT(device);
    return true;
}

// EAX 3.0's listener on EFX's EAX reverb, converted as OpenAL Soft's own EAX layer does (EaxReverbCommitter::commit)
void updateReverb() {
    if (!reverb) return;
    auto gain = [](float mb) { return mb <= -10000.0f ? 0.0f : std::pow(10.0f, mb / 2000.0f); };
    auto set = [](ALenum p, float v, float lo, float hi) { alEffectf(reverb, p, std::clamp(v, lo, hi)); };
    float size = eax.flEnvironmentSize;
    set(AL_EAXREVERB_DENSITY, size*size*size / 16.0f, AL_EAXREVERB_MIN_DENSITY, AL_EAXREVERB_MAX_DENSITY);
    set(AL_EAXREVERB_DIFFUSION, eax.flEnvironmentDiffusion, AL_EAXREVERB_MIN_DIFFUSION, AL_EAXREVERB_MAX_DIFFUSION);
    set(AL_EAXREVERB_GAIN, gain(eax.lRoom), AL_EAXREVERB_MIN_GAIN, AL_EAXREVERB_MAX_GAIN);
    set(AL_EAXREVERB_GAINHF, gain(eax.lRoomHF), AL_EAXREVERB_MIN_GAINHF, AL_EAXREVERB_MAX_GAINHF);
    set(AL_EAXREVERB_GAINLF, gain(eax.lRoomLF), AL_EAXREVERB_MIN_GAINLF, AL_EAXREVERB_MAX_GAINLF);
    set(AL_EAXREVERB_DECAY_TIME, eax.flDecayTime, AL_EAXREVERB_MIN_DECAY_TIME, AL_EAXREVERB_MAX_DECAY_TIME);
    set(AL_EAXREVERB_DECAY_HFRATIO, eax.flDecayHFRatio, AL_EAXREVERB_MIN_DECAY_HFRATIO,
        AL_EAXREVERB_MAX_DECAY_HFRATIO);
    // Not up to the 2.0 allowed: OpenAL Soft's low shelf has the ratio's gain twice at 0 Hz, which at 2 (the hotel's in
    // mission 8) makes up for all of the decay, and a rumble stays for good
    set(AL_EAXREVERB_DECAY_LFRATIO, eax.flDecayLFRatio, AL_EAXREVERB_MIN_DECAY_LFRATIO, 1.6f);
    set(AL_EAXREVERB_REFLECTIONS_GAIN, gain(eax.lReflections), AL_EAXREVERB_MIN_REFLECTIONS_GAIN,
        AL_EAXREVERB_MAX_REFLECTIONS_GAIN);
    set(AL_EAXREVERB_REFLECTIONS_DELAY, eax.flReflectionsDelay, AL_EAXREVERB_MIN_REFLECTIONS_DELAY,
        AL_EAXREVERB_MAX_REFLECTIONS_DELAY);
    float pan1[3] = {eax.vReflectionsPan.x, eax.vReflectionsPan.y, eax.vReflectionsPan.z};
    alEffectfv(reverb, AL_EAXREVERB_REFLECTIONS_PAN, pan1);
    set(AL_EAXREVERB_LATE_REVERB_GAIN, gain(eax.lReverb), AL_EAXREVERB_MIN_LATE_REVERB_GAIN,
        AL_EAXREVERB_MAX_LATE_REVERB_GAIN);
    set(AL_EAXREVERB_LATE_REVERB_DELAY, eax.flReverbDelay, AL_EAXREVERB_MIN_LATE_REVERB_DELAY,
        AL_EAXREVERB_MAX_LATE_REVERB_DELAY);
    float pan2[3] = {eax.vReverbPan.x, eax.vReverbPan.y, eax.vReverbPan.z};
    alEffectfv(reverb, AL_EAXREVERB_LATE_REVERB_PAN, pan2);
    set(AL_EAXREVERB_ECHO_TIME, eax.flEchoTime, AL_EAXREVERB_MIN_ECHO_TIME, AL_EAXREVERB_MAX_ECHO_TIME);
    set(AL_EAXREVERB_ECHO_DEPTH, eax.flEchoDepth, AL_EAXREVERB_MIN_ECHO_DEPTH, AL_EAXREVERB_MAX_ECHO_DEPTH);
    set(AL_EAXREVERB_MODULATION_TIME, eax.flModulationTime, AL_EAXREVERB_MIN_MODULATION_TIME,
        AL_EAXREVERB_MAX_MODULATION_TIME);
    set(AL_EAXREVERB_MODULATION_DEPTH, eax.flModulationDepth, AL_EAXREVERB_MIN_MODULATION_DEPTH,
        AL_EAXREVERB_MAX_MODULATION_DEPTH);
    set(AL_EAXREVERB_AIR_ABSORPTION_GAINHF, gain(eax.flAirAbsorptionHF), AL_EAXREVERB_MIN_AIR_ABSORPTION_GAINHF,
        AL_EAXREVERB_MAX_AIR_ABSORPTION_GAINHF);
    set(AL_EAXREVERB_HFREFERENCE, eax.flHFReference, AL_EAXREVERB_MIN_HFREFERENCE, AL_EAXREVERB_MAX_HFREFERENCE);
    set(AL_EAXREVERB_LFREFERENCE, eax.flLFReference, AL_EAXREVERB_MIN_LFREFERENCE, AL_EAXREVERB_MAX_LFREFERENCE);
    set(AL_EAXREVERB_ROOM_ROLLOFF_FACTOR, eax.flRoomRolloffFactor, AL_EAXREVERB_MIN_ROOM_ROLLOFF_FACTOR,
        AL_EAXREVERB_MAX_ROOM_ROLLOFF_FACTOR);
    alEffecti(reverb, AL_EAXREVERB_DECAY_HFLIMIT, (eax.ulFlags & 0x20) ? AL_TRUE : AL_FALSE);
    alAuxiliaryEffectSloti(slot, AL_EFFECTSLOT_EFFECT, reverb);
}
}

bool IDirectSound8::start() {
    // Movies' soundtracks and Ogg music still play through SDL's audio (show.cpp)
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) fprintf(stderr, "SDL audio: %s\n", SDL_GetError());
#if TARGET_OS_IPHONE
    // SDL deactivates the audio session when its last device closes (the menu music stopping as a
    // mission loads), which silences OpenAL Soft too. A paused device kept open for the whole run
    // keeps the session active.
    static SDL_AudioDeviceID keepSession = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (keepSession) SDL_PauseAudioDevice(keepSession);
    else fprintf(stderr, "SDL audio device: %s\n", SDL_GetError());
#endif
    device = alcOpenDevice(nullptr);
    if (!device) return false;
    // Room for every voice the engine keeps (it holds a buffer per sound object), and one reverb send each
    const ALCint attrs[] = {ALC_MONO_SOURCES, 1024, ALC_STEREO_SOURCES, 128, ALC_MAX_AUXILIARY_SENDS, 1, 0};
    context = alcCreateContext(device, attrs);
    if (!context || !alcMakeContextCurrent(context)) {
        if (context) alcDestroyContext(context);
        alcCloseDevice(device);
        context = nullptr;
        device = nullptr;
        return false;
    }
    alDistanceModel(AL_INVERSE_DISTANCE_CLAMPED);    // DirectSound's rolloff between min and max distance
    SDL_AddEventWatch(lifecycle, nullptr);
    if (alcIsExtensionPresent(device, "ALC_EXT_EFX")) {
        alGetError();
        alGenAuxiliaryEffectSlots(1, &slot);
        alGenEffects(1, &reverb);
        alEffecti(reverb, AL_EFFECT_TYPE, AL_EFFECT_EAXREVERB);
        if (alGetError() != AL_NO_ERROR) {
            if (reverb) alDeleteEffects(1, &reverb);
            if (slot) alDeleteAuxiliaryEffectSlots(1, &slot);
            slot = reverb = 0;
        }
    }
    fprintf(stderr, "Sound: OpenAL Soft on %s%s\n", alcGetString(device, ALC_DEVICE_SPECIFIER),
        reverb ? ", EAX reverb" : "");
    return true;
}
void IDirectSound8::Release() {
    {
        std::lock_guard lock(gate);
        for (auto *b : voices) {
            if (b->source) alDeleteSources(1, &b->source);
            b->source = 0;
        }
    }
    if (reverb) alDeleteEffects(1, &reverb);
    if (slot) alDeleteAuxiliaryEffectSlots(1, &slot);
    slot = reverb = 0;
    SDL_RemoveEventWatch(lifecycle, nullptr);
    alcMakeContextCurrent(nullptr);
    if (context) alcDestroyContext(context);
    if (device) alcCloseDevice(device);
    context = nullptr;
    device = nullptr;
    delete this;
}
bool IDirectSound8::HasReverb() { return reverb != 0; }
void IDirectSound8::SetReverb(const void *p) {
    std::lock_guard lock(gate);
    eax = *static_cast<const EAXLISTENERPROPERTIES *>(p);
    updateReverb();
}
void IDirectSound8::GetReverb(void *p) {
    std::lock_guard lock(gate);
    *static_cast<EAXLISTENERPROPERTIES *>(p) = eax;
}
HRESULT IDirectSound8::CreateSoundBuffer(const DSBUFFERDESC *desc, IDirectSoundBuffer **out, void *) {
    auto &f = *desc->lpwfxFormat;
    if (f.wFormatTag != WAVE_FORMAT_PCM || !f.nSamplesPerSec || (f.nChannels != 1 && f.nChannels != 2) ||
        (f.wBitsPerSample != 8 && f.wBitsPerSample != 16) || f.nBlockAlign != f.nChannels*f.wBitsPerSample/8 ||
        desc->dwBufferBytes < f.nBlockAlign) return -1;
    std::lock_guard lock(gate);
    auto voice = new IDirectSound3DBuffer;
    voice->format = f;
    voice->frequency = f.nSamplesPerSec;
    voice->spatial = voice->positional = desc->dwFlags & DSBCAPS_CTRL3D;
    voice->data = std::make_shared<SoundData>();
    voice->data->pcm.resize(desc->dwBufferBytes - desc->dwBufferBytes % f.nBlockAlign);
    alGenBuffers(1, &voice->data->buffer);
    voices.insert(voice);
    *out = voice;
    return S_OK;
}
HRESULT IDirectSound8::DuplicateSoundBuffer(IDirectSoundBuffer *src, IDirectSoundBuffer **out) {
    std::lock_guard lock(gate);
    auto copy = new IDirectSound3DBuffer(*static_cast<IDirectSound3DBuffer *>(src));
    copy->refs = 1;
    copy->source = 0;
    copy->offset = 0;
    voices.insert(copy);
    *out = copy;
    return S_OK;
}
HRESULT IDirectSoundBuffer::QueryInterface(SoundInterface type, void **out) {
    if (type == IID_IDirectSound3DBuffer && !spatial) return -1;
    *out = static_cast<IDirectSound3DBuffer *>(this);
    AddRef();
    return S_OK;
}
ULONG IDirectSoundBuffer::Release() {
    unsigned n = --refs;
    if (!n) {
        std::lock_guard lock(gate);
        if (source) alDeleteSources(1, &source);
        voices.erase(this);
        delete this;
    }
    return n;
}
HRESULT IDirectSoundBuffer::Lock(DWORD, DWORD, void **out, DWORD *size, void **, DWORD *, DWORD) {
    *out = data->pcm.data();
    *size = data->pcm.size();
    return S_OK;
}
HRESULT IDirectSoundBuffer::Unlock(void *, DWORD, void *, DWORD) {
    std::lock_guard lock(gate);
    // A buffer can't be refilled while a source holds it; the engine only fills new ones
    alBufferData(data->buffer, alFormat(format), data->pcm.data(), ALsizei(data->pcm.size()),
        ALsizei(this->format.nSamplesPerSec));
    return S_OK;
}
HRESULT IDirectSoundBuffer::Play(DWORD, DWORD, DWORD flags) {
    std::lock_guard lock(gate);
    looping = flags & DSBPLAY_LOOPING;
    if (!attach(*this)) return -1;
    alSourcei(source, AL_LOOPING, looping);
    ALint state;
    alGetSourcei(source, AL_SOURCE_STATE, &state);
    if (state != AL_PLAYING) alSourcePlay(source);
    return S_OK;
}
// DirectSound's Stop keeps the position, as a pause
HRESULT IDirectSoundBuffer::Stop() {
    std::lock_guard lock(gate);
    if (source) {
        ALint state;
        alGetSourcei(source, AL_SOURCE_STATE, &state);
        if (state == AL_PLAYING) alSourcePause(source);
    }
    return S_OK;
}
HRESULT IDirectSoundBuffer::GetStatus(DWORD *out) {
    std::lock_guard lock(gate);
    ALint state = AL_STOPPED;
    if (source) alGetSourcei(source, AL_SOURCE_STATE, &state);
    *out = state == AL_PLAYING ? DSBSTATUS_PLAYING : 0;
    return S_OK;
}
HRESULT IDirectSoundBuffer::GetCurrentPosition(DWORD *pos, DWORD *) {
    std::lock_guard lock(gate);
    ALint at = offset;
    if (source) alGetSourcei(source, AL_BYTE_OFFSET, &at);
    *pos = DWORD(at);
    return S_OK;
}
HRESULT IDirectSoundBuffer::SetCurrentPosition(DWORD pos) {
    std::lock_guard lock(gate);
    pos -= pos % format.nBlockAlign;
    if (pos >= data->pcm.size()) pos = 0;
    if (source) {
        ALint state;
        alGetSourcei(source, AL_SOURCE_STATE, &state);
        // A stopped source restarts from its beginning: rewind it so the offset holds
        if (state == AL_STOPPED) alSourceRewind(source);
        alSourcei(source, AL_BYTE_OFFSET, pos);
    } else
        offset = pos;
    return S_OK;
}
HRESULT IDirectSoundBuffer::SetFrequency(DWORD hz) {
    std::lock_guard lock(gate);
    frequency = hz ? hz : format.nSamplesPerSec;
    if (source) alSourcef(source, AL_PITCH, std::clamp(frequency / format.nSamplesPerSec, 0.01f, 8.0f));
    return S_OK;
}
HRESULT IDirectSoundBuffer::SetPan(LONG p) {
    std::lock_guard lock(gate);
    pan = copysignf(1-amplitude(-labs(p)), float(p));
    apply(*this);
    return S_OK;
}
HRESULT IDirectSoundBuffer::SetVolume(LONG v) {
    std::lock_guard lock(gate);
    gain = amplitude(v);
    if (source) alSourcef(source, AL_GAIN, gain);
    return S_OK;
}
HRESULT IDirectSound3DBuffer::SetPosition(float x,float y,float z,DWORD) {
    std::lock_guard lock(gate);
    position = {x,y,z};
    if (source && positional) vector3(source, AL_POSITION, position);
    return S_OK;
}
HRESULT IDirectSound3DBuffer::SetVelocity(float x,float y,float z,DWORD) {
    std::lock_guard lock(gate);
    velocity = {x,y,z};
    if (source && positional) vector3(source, AL_VELOCITY, velocity);
    return S_OK;
}
HRESULT IDirectSound3DBuffer::SetConeOrientation(float x,float y,float z,DWORD) {
    std::lock_guard lock(gate);
    direction = {x,y,z};
    if (source && positional) vector3(source, AL_DIRECTION, direction);
    return S_OK;
}
HRESULT IDirectSound3DBuffer::SetMinDistance(float v,DWORD) {
    std::lock_guard lock(gate); minDistance = v; apply(*this); return S_OK;
}
HRESULT IDirectSound3DBuffer::SetMaxDistance(float v,DWORD) {
    std::lock_guard lock(gate); maxDistance = v; apply(*this); return S_OK;
}
HRESULT IDirectSound3DBuffer::SetConeAngles(DWORD i,DWORD o,DWORD) {
    std::lock_guard lock(gate); inner = i; outer = o; apply(*this); return S_OK;
}
HRESULT IDirectSound3DBuffer::SetConeOutsideVolume(LONG v,DWORD) {
    std::lock_guard lock(gate); outside = amplitude(v); apply(*this); return S_OK;
}
// DS3DMODE_DISABLE plays the 3D buffer at the listener, without 3D processing
HRESULT IDirectSound3DBuffer::SetMode(DWORD mode,DWORD) {
    std::lock_guard lock(gate);
    bool on = spatial && mode != DS3DMODE_DISABLE;
    if (on != positional) { positional = on; apply(*this); }
    return S_OK;
}
HRESULT IDirectSound3DListener::SetAllParameters(const DS3DLISTENER *p,DWORD) {
    std::lock_guard lock(gate);
    bool rolloff = p->flRolloffFactor != listener.flRolloffFactor;
    listener = *p;
    alListener3f(AL_POSITION, p->vPosition.x, p->vPosition.y, -p->vPosition.z);
    alListener3f(AL_VELOCITY, p->vVelocity.x, p->vVelocity.y, -p->vVelocity.z);
    float orient[6] = {p->vOrientFront.x, p->vOrientFront.y, -p->vOrientFront.z,
        p->vOrientTop.x, p->vOrientTop.y, -p->vOrientTop.z};
    alListenerfv(AL_ORIENTATION, orient);
    alDopplerFactor(std::max(p->flDopplerFactor, 0.0f));
    if (p->flDistanceFactor > 0) alSpeedOfSound(343.3f / p->flDistanceFactor);
    if (rolloff)
        for (auto *b : voices)
            if (b->source && b->positional) alSourcef(b->source, AL_ROLLOFF_FACTOR, listener.flRolloffFactor);
    return S_OK;
}
HRESULT IDirectSound3DListener::GetAllParameters(DS3DLISTENER *p) {
    std::lock_guard lock(gate); *p = listener; return S_OK;
}
