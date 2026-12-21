#include <dsound.h>
#include <SDL3/SDL.h>
#include <cmath>
#include <mutex>
#include <set>

namespace {
constexpr int rate = 48000;
SDL_AudioStream *audio;
std::mutex gate;
std::set<IDirectSoundBuffer *> playing;
DS3DLISTENER listener = {sizeof(DS3DLISTENER), {}, {}, {0,0,1}, {0,1,0}, 1, 1, 1};

float amplitude(LONG db) {
    return db <= DSBVOLUME_MIN ? 0.0f : std::pow(10.0f, std::min(db, 0) / 2000.0f);
}
float dot(D3DVECTOR a, D3DVECTOR b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
D3DVECTOR cross(D3DVECTOR a, D3DVECTOR b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}

bool mix(IDirectSoundBuffer &s, float *out, int frames) {
    auto &fmt = s.format;
    float gain = s.gain, pan = s.pan, pitch = s.frequency / rate;
    if (s.spatial) {
        auto &p = listener.vPosition;
        D3DVECTOR d{s.position.x-p.x, s.position.y-p.y, s.position.z-p.z};
        float dist = sqrtf(dot(d,d));
        if (dist > 0.001f) {
            pan = dot(d, cross(listener.vOrientTop, listener.vOrientFront)) / dist;
            float near = std::max(s.minDistance, .001f);
            float delta = std::max(0.0f, std::min(dist, s.maxDistance)-near);
            gain *= near / (near + delta * listener.flRolloffFactor);
            if (s.inner < 360 && dot(s.direction,s.direction) > 0) {
                float cosine = -dot(s.direction, d) / (dist * sqrtf(dot(s.direction,s.direction)));
                float angle = 360.0f/M_PI * acosf(std::clamp(cosine, -1.0f, 1.0f));
                float amount = std::clamp((angle-s.inner)/std::max(0.001f,s.outer-s.inner), 0.0f, 1.0f);
                gain *= 1 + (s.outside-1)*amount;
            }
            float factor = listener.flDopplerFactor * listener.flDistanceFactor / dist;
            float relative = factor * (dot(listener.vVelocity,d) - dot(s.velocity,d));
            pitch *= std::clamp(1.0f + relative/343.0f, .5f, 2.0f);
        }
    }
    pan = std::clamp(pan, -1.0f, 1.0f);
    float left = gain * std::min(1.0f,1.0f-pan), right = gain * std::min(1.0f,1.0f+pan);
    auto src = s.pcm->data();
    const auto count = s.pcm->size()/fmt.nBlockAlign;
    auto sample = [&](size_t i) {
        return fmt.wBitsPerSample == 8 ? (src[i]-128)/128.0f : ((const int16_t *)src)[i]/32768.0f;
    };
    for (int i=0; i<frames; ++i) {
        if (s.cursor >= count) {
            if (!s.looping) { s.cursor = 0; return false; }
            s.cursor = fmod(s.cursor, count);
        }
        size_t a = size_t(s.cursor), b = a+1 < count ? a+1 : s.looping ? 0 : a;
        float frac = s.cursor - a;
        auto at = [&](int c) {
            return sample(a*fmt.nChannels+c)*(1-frac) + sample(b*fmt.nChannels+c)*frac;
        };
        out[2*i] += at(0) * left;
        out[2*i+1] += at(fmt.nChannels-1) * right;
        s.cursor += pitch;
    }
    return true;
}
void SDLCALL fill(void *, SDL_AudioStream *stream, int bytes, int) {
    while (bytes > 0) {
        float samples[2048] = {};
        int frames = std::min(1024, (bytes+7)/8);
        {
            std::lock_guard lock(gate);
            for (auto it = playing.begin(); it != playing.end();) {
                if (mix(**it, samples, frames)) ++it;
                else it = playing.erase(it);
            }
        }
        if (!SDL_PutAudioStreamData(stream, samples, frames*8)) break;
        bytes -= frames*8;
    }
}
}

bool IDirectSound8::start() {
    SDL_AudioSpec spec{SDL_AUDIO_F32,2,rate};
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, fill, nullptr);
    return audio && SDL_ResumeAudioStreamDevice(audio);
}
void IDirectSound8::Release() {
    if (audio) SDL_DestroyAudioStream(audio);
    audio = nullptr;
    playing.clear();
    delete this;
}
HRESULT IDirectSound8::CreateSoundBuffer(const DSBUFFERDESC *desc, IDirectSoundBuffer **out, void *) {
    auto &f = *desc->lpwfxFormat;
    if (f.wFormatTag != WAVE_FORMAT_PCM || !f.nSamplesPerSec || (f.nChannels != 1 && f.nChannels != 2) ||
        (f.wBitsPerSample != 8 && f.wBitsPerSample != 16) || f.nBlockAlign != f.nChannels*f.wBitsPerSample/8 ||
        desc->dwBufferBytes < f.nBlockAlign) return -1;
    auto voice = new IDirectSound3DBuffer;
    voice->format = f;
    voice->frequency = f.nSamplesPerSec;
    voice->spatial = desc->dwFlags & DSBCAPS_CTRL3D;
    voice->pcm = std::make_shared<std::vector<BYTE>>(desc->dwBufferBytes);
    *out = voice;
    return S_OK;
}
HRESULT IDirectSound8::DuplicateSoundBuffer(IDirectSoundBuffer *src, IDirectSoundBuffer **out) {
    std::lock_guard lock(gate);
    auto copy = new IDirectSound3DBuffer(*static_cast<IDirectSound3DBuffer *>(src));
    copy->refs = 1;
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
    if (!n) { Stop(); delete this; }
    return n;
}
HRESULT IDirectSoundBuffer::Lock(DWORD, DWORD, void **out, DWORD *size, void **, DWORD *, DWORD) {
    *out = pcm->data();
    *size = pcm->size();
    return S_OK;
}
HRESULT IDirectSoundBuffer::Play(DWORD, DWORD, DWORD flags) {
    std::lock_guard lock(gate);
    looping = flags & DSBPLAY_LOOPING;
    playing.insert(this);
    return S_OK;
}
HRESULT IDirectSoundBuffer::Stop() { std::lock_guard lock(gate); playing.erase(this); return S_OK; }
HRESULT IDirectSoundBuffer::GetStatus(DWORD *out) {
    std::lock_guard lock(gate);
    *out = playing.count(this) ? DSBSTATUS_PLAYING : 0;
    return S_OK;
}
HRESULT IDirectSoundBuffer::GetCurrentPosition(DWORD *pos, DWORD *) {
    std::lock_guard lock(gate);
    *pos = DWORD(cursor)*format.nBlockAlign;
    return S_OK;
}
HRESULT IDirectSoundBuffer::SetCurrentPosition(DWORD pos) {
    std::lock_guard lock(gate);
    cursor = pos/format.nBlockAlign;
    return S_OK;
}
HRESULT IDirectSoundBuffer::SetFrequency(DWORD hz) {
    std::lock_guard lock(gate);
    frequency = hz ? hz : format.nSamplesPerSec;
    return S_OK;
}
HRESULT IDirectSoundBuffer::SetPan(LONG p) {
    std::lock_guard lock(gate);
    pan = copysignf(1-amplitude(-abs(p)), float(p));
    return S_OK;
}
HRESULT IDirectSoundBuffer::SetVolume(LONG v) { std::lock_guard lock(gate); gain=amplitude(v); return S_OK; }
HRESULT IDirectSound3DBuffer::SetPosition(float x,float y,float z,DWORD) {
    std::lock_guard lock(gate); position = {x,y,z}; return S_OK;
}
HRESULT IDirectSound3DBuffer::SetVelocity(float x,float y,float z,DWORD) {
    std::lock_guard lock(gate); velocity = {x,y,z}; return S_OK;
}
HRESULT IDirectSound3DBuffer::SetConeOrientation(float x,float y,float z,DWORD) {
    std::lock_guard lock(gate); direction = {x,y,z}; return S_OK;
}
HRESULT IDirectSound3DBuffer::SetMinDistance(float v,DWORD) { std::lock_guard lock(gate); minDistance=v; return S_OK; }
HRESULT IDirectSound3DBuffer::SetMaxDistance(float v,DWORD) { std::lock_guard lock(gate); maxDistance=v; return S_OK; }
HRESULT IDirectSound3DBuffer::SetConeAngles(DWORD i,DWORD o,DWORD) {
    std::lock_guard lock(gate); inner=i; outer=o; return S_OK;
}
HRESULT IDirectSound3DBuffer::SetConeOutsideVolume(LONG v,DWORD) {
    std::lock_guard lock(gate); outside=amplitude(v); return S_OK;
}
HRESULT IDirectSound3DBuffer::SetMode(DWORD mode,DWORD) {
    std::lock_guard lock(gate); spatial=mode != DS3DMODE_DISABLE; return S_OK;
}
HRESULT IDirectSound3DListener::SetAllParameters(const DS3DLISTENER *p,DWORD) {
    std::lock_guard lock(gate); listener=*p; return S_OK;
}
HRESULT IDirectSound3DListener::GetAllParameters(DS3DLISTENER *p) {
    std::lock_guard lock(gate); *p=listener; return S_OK;
}
