#include "IGraph/IGraph.h"
#include "ISound/ISound.h"
#include "host.h"
#include "display.h"
#include "rw_data.h"
#include <SDL3/SDL.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#define OV_EXCLUDE_STATIC_CALLBACKS
#include <vorbis/vorbisfile.h>
}
#include <algorithm>
#include <climits>
#include <vector>

extern IDirect3DDevice8 *m_pD3DDevice8;
struct NativeShow;
namespace {
std::vector<NativeShow *> streams;
constexpr AVRational milliseconds{1,1000};
constexpr int sampleRate = 48000;

AVCodecContext *decoder(AVFormatContext *f, int index) {
    if (index < 0) return nullptr;
    auto params = f->streams[index]->codecpar;
    auto codec = avcodec_find_decoder(params->codec_id);
    if (!codec) return nullptr;
    auto context = avcodec_alloc_context3(codec);
    if (!context || avcodec_parameters_to_context(context, params) < 0 ||
        avcodec_open2(context, codec, nullptr) < 0)
        avcodec_free_context(&context);
    return context;
}
}

// FFmpeg reads through the game's file API, so loose tracks and packed
// tracks use the same search order as effects and mission data.
struct NativeShow {
    int file = -1, size = 0;
    OggVorbis_File vorbis = {};
    bool ogg = false;
    int targetBytes = sampleRate*2*sizeof(float)/2;
    AVIOContext *io = nullptr;
    AVFormatContext *format = nullptr;
    AVCodecContext *audio = nullptr, *video = nullptr;
    AVPacket *packet = av_packet_alloc();
    AVFrame *picture = av_frame_alloc(), *samples = av_frame_alloc();
    SwsContext *scaler = nullptr;
    SwrContext *resampler = nullptr;
    SDL_AudioStream *output = nullptr;
    ITexture *texture = nullptr;
    std::vector<float> pcm;
    int audioStream = -1, videoStream = -1;
    unsigned event = ISHOW_EVENT_STOPPED;
    unsigned start = 0, offset = 0, duration = 0, next = 0, interval = 40;
    bool eof = false, pending = false, draining = false;
    int &decoded;

    explicit NativeShow(int &n) : decoded(n) {}
    ~NativeShow() {
        streams.erase(std::remove(streams.begin(), streams.end(), this), streams.end());
        if (output) SDL_DestroyAudioStream(output);
        if (texture) texture->Release();
        swr_free(&resampler);
        sws_freeContext(scaler);
        av_frame_free(&picture);
        av_frame_free(&samples);
        av_packet_free(&packet);
        avcodec_free_context(&video);
        avcodec_free_context(&audio);
        avformat_close_input(&format);
        if (io) av_freep(&io->buffer);
        avio_context_free(&io);
        if (ogg) ov_clear(&vorbis);
        if (file >= 0) dtaClose(file);
    }
    static int read(void *opaque, uint8_t *data, int n) {
        auto &s = *static_cast<NativeShow *>(opaque);
        int got = dtaRead(s.file, data, n);
        return got > 0 ? got : AVERROR_EOF;
    }
    static int64_t seek(void *opaque, int64_t pos, int whence) {
        auto &s = *static_cast<NativeShow *>(opaque);
        if (whence & AVSEEK_SIZE) return s.size;
        if (pos > INT_MAX || pos < INT_MIN) return AVERROR(EINVAL);
        return dtaSeek(s.file, int(pos), whence & ~AVSEEK_FORCE);
    }
    // Use the original Vorbis library for the early Ogg encoders used by
    // this soundtrack. FFmpeg reports overreads on these files.
    bool openVorbis() {
        if (!pISndDriver->IsInit()) return false;
        ov_callbacks cb = {
            [](void *p, size_t size, size_t count, void *ctx) -> size_t {
                if (!size || count > INT_MAX/size) return 0;
                int n = read(ctx, static_cast<uint8_t *>(p), size*count);
                return n > 0 ? size_t(n)/size : 0;
            },
            [](void *ctx, ogg_int64_t pos, int whence) {
                return seek(ctx, pos, whence) < 0 ? -1 : 0;
            },
            nullptr,
            [](void *ctx) -> long { return seek(ctx, 0, SEEK_CUR); }
        };
        if (ov_open_callbacks(this, &vorbis, nullptr, 0, cb) != 0) return false;
        ogg = true;
        auto info = ov_info(&vorbis, -1);
        if (!info || info->channels <= 0 || info->channels > 8 || info->rate <= 0) return false;
        double seconds = ov_time_total(&vorbis, -1);
        if (seconds > 0) duration = unsigned(seconds * 1000);
        SDL_AudioSpec spec{SDL_AUDIO_S16, info->channels, int(info->rate)};
        targetBytes = spec.freq*spec.channels*sizeof(int16_t)/2;
        output = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (!output) return false;
        streams.push_back(this);
        return true;
    }
    bool open(const char *name) {
        file = dtaOpen(name, false);
        if (file < 0) return false;
        size = dtaSeek(file, 0, SEEK_END);
        if (size <= 0 || dtaSeek(file, 0, SEEK_SET) != 0) return false;
        const char *ext = strrchr(name, '.');
        if (ext && !strcasecmp(ext, ".ogg")) return openVorbis();
        format = avformat_alloc_context();
        if (!packet || !samples || !picture || !format) return false;
        auto buffer = static_cast<uint8_t *>(av_malloc(32768));
        if (!buffer) return false;
        io = avio_alloc_context(buffer, 32768, 0, this, read, nullptr, seek);
        if (!io) { av_free(buffer); return false; }
        format->pb = io;
        format->flags |= AVFMT_FLAG_CUSTOM_IO;
        if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0 ||
            avformat_find_stream_info(format, nullptr) < 0) return false;
        if (format->duration > 0) duration = av_rescale(format->duration, 1000, AV_TIME_BASE);
        videoStream = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (videoStream >= 0) {
            video = decoder(format, videoStream);
            if (!video || video->width < 1 || video->height < 1 ||
                video->width > 4096 || video->height > 4096) return false;
            AVRational fps = av_guess_frame_rate(format, format->streams[videoStream], nullptr);
            if (fps.num > 0 && fps.den > 0) interval = std::max<int64_t>(1, av_rescale(1000, fps.den, fps.num));
            texture = pGlobalIGraph->CreateITexture();
            if (!texture || texture->Create(nullptr, nullptr,
                    ITC_EMPTY|ITC_TRUECOLOR|ITC_ANYSIZE|ITC_UNCACHED, video->width, video->height, 1) != I3D_OK)
                return false;
            if (texture->GetFormat() != D3DFMT_A8R8G8B8 && texture->GetFormat() != D3DFMT_X8R8G8B8) return false;
        }
        if (pISndDriver->IsInit()) {
            audioStream = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
            audio = decoder(format, audioStream);
            if (audio) {
                SDL_AudioSpec spec{SDL_AUDIO_F32,2,sampleRate};
                output = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
            }
        }
        if (!video && !output) return false;
        streams.push_back(this);
        return true;
    }
    unsigned position() const {
        return event == ISHOW_EVENT_PLAYING ? offset + (timeGetTime()-start) : offset;
    }
    bool rewindTo(unsigned ms) {
        auto timestamp = av_rescale(ms, AV_TIME_BASE, 1000);
        if (ogg) {
            if (ov_time_seek(&vorbis, ms / 1000.0) < 0) return false;
        } else if (av_seek_frame(format, -1, timestamp, AVSEEK_FLAG_BACKWARD) < 0) return false;
        if (audio) avcodec_flush_buffers(audio);
        if (video) avcodec_flush_buffers(video);
        if (output) SDL_ClearAudioStream(output);
        swr_free(&resampler);
        av_frame_unref(picture);
        av_packet_unref(packet);
        decoded = 0;
        next = offset = ms;
        start = timeGetTime();
        pending = eof = draining = false;
        return true;
    }
    void queueAudio() {
        if (!resampler) {
            AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
            if (swr_alloc_set_opts2(&resampler, &stereo, AV_SAMPLE_FMT_FLT, sampleRate,
                &samples->ch_layout, AVSampleFormat(samples->format), samples->sample_rate, 0, nullptr) < 0 ||
                swr_init(resampler) < 0) {
                swr_free(&resampler);
                return;
            }
        }
        int count = swr_get_out_samples(resampler, samples->nb_samples);
        if (count < 1) return;
        pcm.resize(size_t(count)*2);
        auto dst = reinterpret_cast<uint8_t *>(pcm.data());
        int n = swr_convert(resampler, &dst, count, samples->extended_data, samples->nb_samples);
        if (n > 0) SDL_PutAudioStreamData(output, pcm.data(), n * 2 * sizeof(float));
    }
    void uploadVideo() {
        scaler = sws_getCachedContext(scaler, picture->width, picture->height, AVPixelFormat(picture->format),
                                      video->width, video->height, AV_PIX_FMT_BGRA, SWS_BILINEAR,
                                      nullptr, nullptr, nullptr);
        if (!scaler) return;
        unsigned pitch = 0;
        uint8_t *dst[] = {static_cast<uint8_t *>(texture->Lock(nullptr, pitch, 0)), nullptr, nullptr, nullptr};
        if (!dst[0]) return;
        int strides[] = {int(pitch), 0, 0, 0};
        sws_scale(scaler, picture->data, picture->linesize, 0, picture->height, dst, strides);
        texture->Unlock();
        ++decoded;
    }
    void decodeAudio(const AVPacket *pkt) {
        if (!output || avcodec_send_packet(audio, pkt) < 0) return;
        while (avcodec_receive_frame(audio, samples) == 0) {
            queueAudio();
            av_frame_unref(samples);
        }
    }
    // Called on the engine thread. Keep music buffered ahead of playback.
    // For a movie, keep the next decoded frame until its presentation time.
    void update() {
        if (event != ISHOW_EVENT_PLAYING) return;
        unsigned now = position();
        while (!eof) {
            if (video) {
                if (pending) {
                    if (next > now) break;
                    uploadVideo();
                    av_frame_unref(picture);
                    pending = false;
                }
                int err = avcodec_receive_frame(video, picture);
                if (!err) {
                    auto pts = picture->best_effort_timestamp;
                    next = pts == AV_NOPTS_VALUE ? decoded*interval : unsigned(std::max<int64_t>(0,
                        av_rescale_q(pts, format->streams[videoStream]->time_base, milliseconds)));
                    pending = true;
                    continue;
                }
            } else if (SDL_GetAudioStreamQueued(output) >= targetBytes) break;
            if (ogg) {
                char data[16384];
                int bitstream;
                auto bytes = ov_read(&vorbis, data, sizeof(data), 0, 2, 1, &bitstream);
                if (bytes == OV_HOLE) continue;
                if (bytes <= 0 || !SDL_PutAudioStreamData(output, data, bytes)) {
                    SDL_FlushAudioStream(output);
                    eof = true;
                }
                continue;
            }
            if (draining) { eof = true; break; }
            if (av_read_frame(format, packet) < 0) {
                draining = true;
                decodeAudio(nullptr);
                if (output) SDL_FlushAudioStream(output);
                if (video) avcodec_send_packet(video, nullptr);
                continue;
            }
            if (video && packet->stream_index == videoStream) avcodec_send_packet(video, packet);
            if (output && packet->stream_index == audioStream) decodeAudio(packet);
            av_packet_unref(packet);
        }
        if (eof && (video ? now >= next+interval : SDL_GetAudioStreamQueued(output) <= 0)) {
            event = ISHOW_EVENT_STOPPED;
            offset = duration ? duration : now;
        }
    }
};

void mafia::updateMedia() {
    for (auto s : streams) s->update();
}

IShow::IShow() : m_Init(false), m_RefCount(1), m_Flags(0), m_Volume(1), m_RegionList(1),
                 m_DecodedFrameNum(0), m_StreamDone(true), m_native(nullptr) { SetRect(nullptr); }
IShow::~IShow() { Close(); }
int IShow::AddRef() { return ++m_RefCount; }
int IShow::Release() { int r = --m_RefCount; if (!r) delete this; return r; }
bool IShow::IsInit() { return m_Init; }
LS3D_RESULT IShow::Open(const char *name, uint flags) {
    Close();
    if (!name) return I3DERR_INVALIDPARAMS;
    auto ext = strrchr(name, '.');
    if ((mafia::options.noMovies || mafia::quitRequested) && ext && (!strcasecmp(ext, ".avi") || !strcasecmp(ext, ".bik")))
        return I3DERR_NOFILE;
    m_native = new NativeShow(m_DecodedFrameNum);
    if (!m_native->open(name)) {
        Close();
        return I3DERR_NOFILE;
    }
    m_Flags = flags;
    m_Init = true;
    SetVolume(m_Volume);
    if (m_native->video) {
        REGION_STRUCT r = {};
        r.texture = m_native->texture;
        r.sx = m_native->video->width;
        r.sy = m_native->video->height;
        m_RegionList.push_back(r);
        m_PrepareVerts();
    }
    return I3D_OK;
}
void IShow::Close() {
    m_RegionList.clear();
    delete m_native;
    m_native = nullptr;
    m_DecodedFrameNum = 0;
    m_Init = false;
    m_StreamDone = true;
}
LS3D_RESULT IShow::Play() {
    if (!m_Init) return I3DERR_NOTINITIALIZED;
    auto &s = *m_native;
    if (s.event == ISHOW_EVENT_PLAYING) return I3D_OK;
    if (s.eof && s.event == ISHOW_EVENT_STOPPED) s.rewindTo(0);
    s.event = ISHOW_EVENT_PLAYING;
    s.start = timeGetTime();
    s.update();
    if (s.output) SDL_ResumeAudioStreamDevice(s.output);
    return I3D_OK;
}
LS3D_RESULT IShow::Stop() {
    if (!m_Init) return I3DERR_NOTINITIALIZED;
    if (m_native->output) SDL_PauseAudioStreamDevice(m_native->output);
    m_native->event = ISHOW_EVENT_STOPPED;
    return SetCurrentPos(0);
}
LS3D_RESULT IShow::Pause() {
    if (!m_Init) return I3DERR_NOTINITIALIZED;
    if (m_native->output) SDL_PauseAudioStreamDevice(m_native->output);
    m_native->offset = m_native->position();
    m_native->event = ISHOW_EVENT_PAUSED;
    return I3D_OK;
}
void IShow::m_PrepareVerts() {
    if (!m_RegionList.size()) return;
    auto &v = m_RegionList[0].verts;
    for (int i=0; i<4; ++i) {
        float u = i&1, t = i>>1;
        v[i] = {m_Rect.left + u*m_Rect.right - .5f, m_Rect.top + t*m_Rect.bottom - .5f,
                0, 1, 0xffffffff, 0, u, t};
    }
}
LS3D_RESULT IShow::SetRect(RECT *rc) {
    m_Rect = rc ? *rc : RECT{0,0,metal::width(),metal::height()};
    m_PrepareVerts();
    return I3D_OK;
}
LS3D_RESULT IShow::GetRect(RECT *rc) { *rc = m_Rect; return I3D_OK; }
LS3D_RESULT IShow::GetVideoRect(RECT *rc) {
    if (!m_Init || !m_native->video) return I3DERR_NOTINITIALIZED;
    *rc = {0, 0, m_native->video->width, m_native->video->height};
    return I3D_OK;
}
uint IShow::GetEvent() {
    if (!m_Init) return ISHOW_EVENT_NONE;
    m_native->update();
    return m_native->event;
}
LS3D_RESULT IShow::SetCurrentPos(uint pos) {
    if (!m_Init) return I3DERR_NOTINITIALIZED;
    return m_native->rewindTo(pos) ? I3D_OK : I3DERR_GENERIC;
}
LS3D_RESULT IShow::GetCurrentPos(uint *pos) {
    if (!m_Init) return I3DERR_NOTINITIALIZED;
    *pos = m_native->position();
    return I3D_OK;
}
LS3D_RESULT IShow::SetVolume(float v) {
    m_Volume = std::clamp(v, 0.f, 1.f);
    if (m_native && m_native->output) SDL_SetAudioStreamGain(m_native->output, m_Volume);
    return I3D_OK;
}
int IShow::GetRegionCnt() { return m_RegionList.size(); }
REGION_STRUCT *IShow::GetRegions() { return m_RegionList.size() ? &m_RegionList[0] : nullptr; }
LS3D_RESULT IShow::ProcessBinkFrame() {
    if (!m_Init) return I3DERR_NOTINITIALIZED;
    m_native->update();
    return I3D_OK;
}
LS3D_RESULT IShow::RenderCurrentFrame() {
    if (!m_Init || !m_native->video) return I3DERR_NOTINITIALIZED;
    auto &r = m_RegionList[0];
    m_pD3DDevice8->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    m_pD3DDevice8->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    m_pD3DDevice8->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    m_pD3DDevice8->SetRenderState(D3DRS_FOGENABLE, FALSE);
    m_pD3DDevice8->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    m_pD3DDevice8->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    m_pD3DDevice8->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    m_pD3DDevice8->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    pGlobalIGraph->SetTexture(r.texture);
    return pGlobalIGraph->DrawPrimitiveList(PT_TRIANGLESTRIP, 2, r.verts, LS3D_STREAM_TLVERTEX);
}
LS3D_RESULT IShow::RenderVideoUntilKeyPressOrEnd() {
    if (!m_Init || !m_native->video) return I3DERR_NOTINITIALIZED;
    Play();
    int displayed = -1;
    mafia::tapped();  // only a tap from now on skips
    bool wasCutscene = mafia::cutscenePlaying;
    mafia::cutscenePlaying = true;  // no touch controls over a movie
    while (GetEvent() == ISHOW_EVENT_PLAYING) {
        pGlobalIGraph->ProcessWinMessages();
        pGlobalIGraph->UpdateKeyboardData();
        // A key, or a tap or click (the original only took keys)
        if (mafia::quitRequested || pGlobalIGraph->ReadKey() || mafia::tapped()) { Stop(); break; }
        if (displayed == m_DecodedFrameNum) { Sleep(1); continue; }
        displayed = m_DecodedFrameNum;
        pGlobalIGraph->Clear(0, 1, D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER);
        pGlobalIGraph->BeginScene();
        RenderCurrentFrame();
        pGlobalIGraph->EndScene();
        pGlobalIGraph->Present();
    }
    mafia::cutscenePlaying = wasCutscene;
    pGlobalIGraph->SetTexture(nullptr);
    pGlobalIGraph->ResetRenderProps();
    return I3D_OK;
}

// The original AC3 interface is unused by the PC game.
LS3D_RESULT IShow::AC3Open(const char *name, uint flags) { return Open(name, flags); }
void IShow::AC3Close() { Close(); }
LS3D_RESULT IShow::AC3Play(bool) { m_StreamDone = false; return Play(); }
LS3D_RESULT IShow::AC3Stop() { m_StreamDone = true; return Stop(); }
LS3D_RESULT IShow::AC3Pause() { return Pause(); }
LS3D_RESULT IShow::AC3SetCurrentTime(int ms) { return SetCurrentPos(std::max(ms, 0)); }
LS3D_RESULT IShow::AC3GetCurrentTime(int *time) {
    unsigned ms = 0;
    auto result = GetCurrentPos(&ms);
    *time = int(ms);
    return result;
}
