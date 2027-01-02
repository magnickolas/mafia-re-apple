#include "display.h"
#include "shader.h"
#include "sun.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <ImageIO/ImageIO.h>
#include <SDL3/SDL.h>
#if TARGET_OS_IPHONE
#include "ios/ios.h"
#include "ios/touch.h"
#include "pad.h"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace metal {
namespace {
constexpr MTLPixelFormat format = MTLPixelFormatBGRA8Unorm;
id<MTLDevice> gpu;
id<MTLCommandQueue> queue;
id<MTLLibrary> shaders;
id<MTLTexture> color, depth, white, msColor, msDepth;
id<MTLTexture> sunFar;  // the shadows' map
id<MTLRenderPipelineState> sunCasters[2];
id<MTLDepthStencilState> sunNearest;
id<MTLTexture> sunShade, sunBeam;  // --sun-rays' own pictures, made with its first use
id<MTLRenderPipelineState> sunPasses[3];
int samples;
SDL_MetalView view;
CAMetalLayer *layer;
bool measurePresentation;
id<MTLCommandBuffer> commands;
id<MTLRenderCommandEncoder> encoder;
id<MTLRenderPipelineState> blit;
#if TARGET_OS_IPHONE
// The touch controls over the game: drawn by CoreGraphics when they change, one texture per frame in flight
SDL_Window *sdlWindow;
id<MTLRenderPipelineState> overlayPipeline;
id<MTLTexture> overlays[3];
int overlayCurrent = -1;
std::vector<uint8_t> overlayPixels;
std::vector<CGRect> overlayStale[3];  // in points: what each texture lacks of overlayPixels
#endif
std::unordered_map<unsigned, id<MTLRenderPipelineState>> pipelines;
// The same, compiled for one combination of texture stages, alpha test and fog; the last is the Kind
using Settings = std::array<uint32_t, 18>;
// The shaders: the usual ones, water's, those with Spots, and vehicles', which have the last's vertices
enum Kind : uint32_t { Plain, Moving, Spotlit, Painted };
NSString *const vertexShaders[] = {@"transform", @"transformWater", @"transformSpots", @"transformSpots"};
NSString *const pixelShaders[] = {@"shade", @"shadeWater", @"shadeSpots", @"shadeCar"};
struct Variant {
    id<MTLRenderPipelineState> state;
    std::atomic<bool> ready;
};
std::map<Settings, std::shared_ptr<Variant>> variants;
std::unordered_map<unsigned, id<MTLSamplerState>> samplers;
std::unordered_map<unsigned, id<MTLDepthStencilState>> depthStates;
float curve[768];

#if TARGET_OS_IPHONE
// iOS refuses GPU work from an app that is not in the foreground: after the lock
// screen, the app switcher or a trip to Settings. SDL reports the change from the
// UIApplication callbacks while events are pumped; hold rendering until it is back.
std::atomic<bool> background;
bool SDLCALL lifecycle(void *, SDL_Event *e) {
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        background = true;
        mafia::ios::trace("app leaves the foreground: rendering paused");
    } else if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        background = false;
        mafia::ios::trace("app back in the foreground: rendering resumed");
    } else if (e->type == SDL_EVENT_LOW_MEMORY) {
        mafia::ios::trace("iOS memory warning");
    } else if (e->type == SDL_EVENT_TERMINATING) {
        mafia::ios::trace("iOS is terminating the app");
    }
    return true;
}
void waitForeground() {
    while (background) {
        SDL_PumpEvents();
        SDL_Delay(50);
    }
}
#else
void waitForeground() {}
#endif

// Keep each frame's vertices alive until the GPU has finished reading them.
struct Frame {
    id<MTLCommandBuffer> pending;
    std::vector<id<MTLBuffer>> chunks;
    size_t index = 0, offset = 0;
    void wait() {
        if (!pending) return;
        [pending waitUntilCompleted];
        if (pending.error) {
#if TARGET_OS_IPHONE
            // A frame iOS refused or lost is not worth the game: note it and go on.
            std::string line = std::string("GPU frame failed: ") + pending.error.localizedDescription.UTF8String;
            fprintf(stderr, "%s\n", line.c_str());
            mafia::ios::trace(line.c_str());
#else
            throw std::runtime_error(pending.error.localizedDescription.UTF8String);
#endif
        }
        pending = nil;
        index = offset = 0;
    }
    id<MTLBuffer> copy(const void *src, size_t size, size_t &start) {
        if (index < chunks.size() && offset + size > chunks[index].length) {
            ++index;
            offset = 0;
        }
        if (index == chunks.size()) chunks.emplace_back(nil);
        if (!chunks[index] || chunks[index].length < size) {
            chunks[index] = [gpu newBufferWithLength:std::max<size_t>(size, 2 << 20)
                                             options:MTLResourceStorageModeShared];
            if (!chunks[index]) throw std::bad_alloc();
        }
        auto buffer = chunks[index];
        memcpy(static_cast<char *>(buffer.contents) + offset, src, size);
        start = offset;
        offset = (offset + size + 15) & ~size_t(15);
        return buffer;
    }
};
std::array<Frame, 3> frames;
size_t current;
uint64_t submitted;
// Small textures given back, such as the shadows', which are drawn anew each frame: for the next of the same size once
// no frame in flight can still read them.
struct Spare { id<MTLTexture> texture; uint64_t since; };
std::deque<Spare> spares;
Frame &frame() { return frames[current]; }
void begin() {
    if (commands) return;
    waitForeground();
    frame().wait();
    commands = [queue commandBuffer];
}
void endPass() {
    [encoder endEncoding];
    encoder = nil;
}
void submit() {
    if (!commands) return;
    endPass();
    waitForeground();
    [commands commit];
    frame().pending = commands;
    commands = nil;
    current = (current + 1) % frames.size();
    ++submitted;
}
void sync() {
    submit();
    for (auto &f : frames) f.wait();
}
MTLBlendFactor blend(unsigned factor) {
    constexpr MTLBlendFactor factors[] = {
        MTLBlendFactorZero, MTLBlendFactorZero, MTLBlendFactorOne, MTLBlendFactorSourceColor,
        MTLBlendFactorOneMinusSourceColor, MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
        MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha, MTLBlendFactorDestinationColor,
        MTLBlendFactorOneMinusDestinationColor, MTLBlendFactorSourceAlphaSaturated
    };
    return factor < std::size(factors) ? factors[factor] : MTLBlendFactorOne;
}
// The pixel shader for these settings, or for any
id<MTLFunction> shade(const Settings *settings, Kind kind, uint32_t mark) {
    auto values = [MTLFunctionConstantValues new];
    const bool fixed = settings;
    [values setConstantValue:&fixed type:MTLDataTypeBool atIndex:0];
    [values setConstantValue:&mark type:MTLDataTypeUInt atIndex:17];
    const Settings any{};
    [values setConstantValues:(settings ? *settings : any).data() + 1 type:MTLDataTypeUInt withRange:NSMakeRange(1, 16)];
    NSError *error = nil;
    id<MTLFunction> f = [shaders newFunctionWithName:pixelShaders[kind] constantValues:values error:&error];
    if (!f) throw std::runtime_error(error.localizedDescription.UTF8String);
    return f;
}
MTLRenderPipelineDescriptor *describe(unsigned src, unsigned dst, bool display, const Settings *settings, Kind kind = Plain) {
    auto p = [MTLRenderPipelineDescriptor new];
    p.vertexFunction = [shaders newFunctionWithName:display ? @"fullscreen" : vertexShaders[kind]];
    p.fragmentFunction = display ? [shaders newFunctionWithName:@"display"] : shade(settings, kind, !g_sunRays ? 0 : !src ? 1 : src == SunShade ? 2 : 0);
    p.colorAttachments[0].pixelFormat = format;
    if (!display) {
        p.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        p.rasterSampleCount = samples;
    }
    if (src) {
        auto a = p.colorAttachments[0];
        a.blendingEnabled = YES;
        a.sourceRGBBlendFactor = a.sourceAlphaBlendFactor = blend(src);
        a.destinationRGBBlendFactor = a.destinationAlphaBlendFactor = blend(dst);
        // The frame's alpha (fixed.metal) stays that of what is behind. Shadows are taken from it.
        if (g_sunRays) {
            a.sourceAlphaBlendFactor = MTLBlendFactorZero;
            a.destinationAlphaBlendFactor = MTLBlendFactorOne;
            if (src == SunShade) {
                a.writeMask = MTLColorWriteMaskAlpha;
                a.alphaBlendOperation = MTLBlendOperationReverseSubtract;
                a.sourceAlphaBlendFactor = a.destinationAlphaBlendFactor = MTLBlendFactorOne;
            }
        }
    }
    return p;
}
id<MTLRenderPipelineState> pipeline(unsigned src, unsigned dst, bool display = false, Kind kind = Plain) {
    NSError *error = nil;
    auto result = [gpu newRenderPipelineStateWithDescriptor:describe(src, dst, display, nullptr, kind) error:&error];
    if (!result) throw std::runtime_error(error.localizedDescription.UTF8String);
    return result;
}
// The pipeline made for a draw's own settings. It's compiled in the background, so that a new combination doesn't hold up
// the frame: until then the one that takes any settings draws the same.
id<MTLRenderPipelineState> pipeline(const State &s) {
    const unsigned blending = (s.srcBlend << 8) | s.dstBlend;
    Settings key{blending};
    const Stage *stage = s.uniforms.stage;
    for (int i = 0; i < 2 && stage[i].color > 1; ++i) {
        const uint32_t values[] = {stage[i].color, stage[i].first, stage[i].second, stage[i].alpha,
                                   stage[i].alphaFirst, stage[i].alphaSecond, stage[i].uv};
        std::copy(std::begin(values), std::end(values), key.begin() + 1 + i * 7);
    }
    key[15] = s.uniforms.alphaTest;
    key[16] = s.uniforms.fog;
    const Kind kind = s.car ? Painted : s.water ? Moving : s.spots ? Spotlit : Plain;
    key[17] = kind;
    auto &v = variants[key];
    if (!v) {
        v = std::make_shared<Variant>();
        auto made = v;
        [gpu newRenderPipelineStateWithDescriptor:describe(s.srcBlend, s.dstBlend, false, &key, kind)
                                completionHandler:^(id<MTLRenderPipelineState> state, NSError *error) {
            if (!state) { fprintf(stderr, "Shader variant: %s\n", error.localizedDescription.UTF8String); return; }
            made->state = state;
            made->ready = true;
        }];
    }
    if (v->ready) return v->state;
    auto &p = pipelines[key[17] << 16 | blending];
    if (!p) p = pipeline(s.srcBlend, s.dstBlend, false, kind);
    return p;
}
id<MTLSamplerState> sampler(unsigned key) {
    auto &result = samplers[key];
    if (!result) {
        auto d = [MTLSamplerDescriptor new];
        d.sAddressMode = key & 1 ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
        d.tAddressMode = key & 2 ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
        d.minFilter = key & 4 ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
        d.magFilter = key & 8 ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
        d.mipFilter = MTLSamplerMipFilter((key >> 4) & 3);
        if (d.mipFilter == MTLSamplerMipFilterLinear && (key & 12) == 12)
            d.maxAnisotropy = 4;
        result = [gpu newSamplerStateWithDescriptor:d];
    }
    return result;
}
id<MTLTexture> makeTexture(int w, int h, int levels, MTLPixelFormat fmt, MTLTextureUsage usage, int count = 1) {
    auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:w height:h mipmapped:NO];
    d.mipmapLevelCount = levels;
    d.storageMode = fmt == MTLPixelFormatDepth32Float ? MTLStorageModePrivate : MTLStorageModeShared;
    if (count > 1) {
        d.textureType = MTLTextureType2DMultisample;
        d.sampleCount = count;
        d.storageMode = MTLStorageModePrivate;
    }
    d.usage = usage;
    auto t = [gpu newTextureWithDescriptor:d];
    if (!t) throw std::bad_alloc();
    return t;
}
}

int width() { return int(color.width); }
int height() { return int(color.height); }
static void makeTargets(int w, int h) {
    color = makeTexture(w, h, 1, format, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
    depth = makeTexture(w, h, 1, MTLPixelFormatDepth32Float, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
    sunShade = sunBeam = nil;
    if (samples > 1) {
        msColor = makeTexture(w, h, 1, format, MTLTextureUsageRenderTarget, samples);
        msDepth = makeTexture(w, h, 1, MTLPixelFormatDepth32Float, MTLTextureUsageRenderTarget, samples);
    }
}
void resize(int w, int h) {
    @autoreleasepool {
        sync();
        makeTargets(w, h);
        clear(true, 0, true, 1);
    }
}
bool start(SDL_Window *window, int w, int h, bool vsync, bool stats, int requestedSamples) {
    @autoreleasepool {
        gpu = MTLCreateSystemDefaultDevice();
        if (!gpu) {
            fprintf(stderr, "Metal is unavailable\n");
            return false;
        }
        samples = [gpu supportsTextureSampleCount:requestedSamples] ? requestedSamples : 1;
#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
        // Before the A9 the GPU neither resolves depth nor keeps the samples it has resolved (clear needs both)
        if (![gpu supportsFeatureSet:MTLFeatureSet_iOS_GPUFamily3_v1]) samples = 1;
#endif
        // The shadows' map is 16-bit depth, new in iOS 13
        if (@available(iOS 13.0, *)) {} else g_sunRays = false;
        queue = [gpu newCommandQueue];
#if TARGET_OS_IPHONE
        SDL_AddEventWatch(lifecycle, nullptr);
#endif
        if (window) {
            view = SDL_Metal_CreateView(window);
            if (!view) return false;
            layer = (__bridge CAMetalLayer *)SDL_Metal_GetLayer(view);
            layer.pixelFormat = format;
            layer.device = gpu;
#if TARGET_OS_OSX
            layer.displaySyncEnabled = vsync;
            const int synced = layer.displaySyncEnabled;
#else
            const int synced = 1;  // iOS always presents on the display's refresh
#endif
            measurePresentation = stats;
            if (stats) fprintf(stderr, "Drawable %.0fx%.0f, sync %d, buffers %lu\n",
                layer.drawableSize.width, layer.drawableSize.height, synced,
                (unsigned long)layer.maximumDrawableCount);
        }
        NSError *error = nil;
        auto compile = [MTLCompileOptions new];
        if (@available(iOS 14.0, *)) compile.preserveInvariance = YES;
        else compile.languageVersion = MTLLanguageVersion2_1;  // the first with [[invariant]], which needs no option there
        shaders = [gpu newLibraryWithSource:[NSString stringWithUTF8String:shaderSource] options:compile error:&error];
        if (!shaders) {
            fprintf(stderr, "Shader error: %s\n", error.localizedDescription.UTF8String);
            return false;
        }
        blit = pipeline(0, 0, true);
#if TARGET_OS_IPHONE
        sdlWindow = window;
        {
            auto p = [MTLRenderPipelineDescriptor new];
            p.vertexFunction = [shaders newFunctionWithName:@"fullscreen"];
            p.fragmentFunction = [shaders newFunctionWithName:@"overlay"];
            auto a = p.colorAttachments[0];
            a.pixelFormat = format;
            a.blendingEnabled = YES;
            a.sourceRGBBlendFactor = a.sourceAlphaBlendFactor = MTLBlendFactorOne;  // premultiplied
            a.destinationRGBBlendFactor = a.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            overlayPipeline = [gpu newRenderPipelineStateWithDescriptor:p error:&error];
            if (!overlayPipeline) fprintf(stderr, "Overlay: %s\n", error.localizedDescription.UTF8String);
        }
#endif
        makeTargets(w, h);
        white = makeTexture(1, 1, 1, format, MTLTextureUsageShaderRead);
        uint32_t pixel = 0xffffffff;
        [white replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&pixel bytesPerRow:4];
        for (int i = 0; i < 768; ++i) curve[i] = (i % 256) / 255.f;
        fprintf(stderr, "Metal: %s, %d x %d%s\n", gpu.name.UTF8String, w, h, window ? "" : " offscreen");
        if (stats) fprintf(stderr, "Metal samples: %d\n", samples);
        clear(true, 0, true, 1);
        return true;
    }
}
void stop() {
    @autoreleasepool {
        sync();
        for (auto &f : frames) f.chunks.clear();
        spares.clear();
        pipelines.clear();
        variants.clear();
        samplers.clear();
        depthStates.clear();
        white = color = depth = msColor = msDepth = sunShade = sunBeam = sunFar = nil;
        sunCasters[0] = sunCasters[1] = nil;
        sunNearest = nil;
        for (auto &p : sunPasses) p = nil;
        blit = nil;
#if TARGET_OS_IPHONE
        overlayPipeline = nil;
        for (auto &t : overlays) t = nil;
        overlayCurrent = -1;
        sdlWindow = nullptr;
#endif
        shaders = nil;
        queue = nil;
        layer = nil;
        if (view) SDL_Metal_DestroyView(view);
        view = nullptr;
        gpu = nil;
    }
}
void *texture(int w, int h, int levels) {
    @autoreleasepool {
        // begin has waited for the frame before the last ones, whose number is submitted - frames.size()
        for (auto s = spares.begin(); s != spares.end() && s->since + frames.size() < submitted; ++s)
            if (int(s->texture.width) == w && int(s->texture.height) == h && int(s->texture.mipmapLevelCount) == levels) {
                auto t = s->texture;
                spares.erase(s);
                return (__bridge_retained void *)t;
            }
        return (__bridge_retained void *)makeTexture(w, h, levels, format, MTLTextureUsageShaderRead);
    }
}
void upload(void *handle, int level, int w, int h, const void *bgra) {
    auto t = (__bridge id<MTLTexture>)handle;
    [t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:level withBytes:bgra bytesPerRow:w*4];
}
void release(void *handle) {
    if (!handle) return;
    @autoreleasepool {
        auto t = (__bridge_transfer id<MTLTexture>)handle;
        if (!gpu || t.width > 128 || t.height > 128) return;
        spares.push_back({t, submitted});
        if (spares.size() > 512) spares.pop_front();
    }
}
void gamma(const uint16_t *r, const uint16_t *g, const uint16_t *b) {
    for (int i = 0; i < 256; ++i) {
        curve[i] = r[i] / 65535.f;
        curve[256+i] = g[i] / 65535.f;
        curve[512+i] = b[i] / 65535.f;
    }
}

void clear(bool rgb, uint32_t argb, bool zbuffer, float z) {
    @autoreleasepool {
        begin();
        endPass();
        auto pass = [MTLRenderPassDescriptor renderPassDescriptor];
        auto a = pass.colorAttachments[0];
        a.texture = color;
        a.loadAction = rgb ? MTLLoadActionClear : MTLLoadActionLoad;
        a.storeAction = MTLStoreActionStore;
        a.clearColor = MTLClearColorMake(((argb>>16)&255)/255., ((argb>>8)&255)/255., (argb&255)/255., 1);
        pass.depthAttachment.texture = depth;
        pass.depthAttachment.loadAction = zbuffer ? MTLLoadActionClear : MTLLoadActionLoad;
        pass.depthAttachment.storeAction = MTLStoreActionStore;
        pass.depthAttachment.clearDepth = 1 - z;
        if (samples > 1) {
            // LS3D may clear depth alone between the sky, world and HUD.
            // Retain individual samples as well as a readable, resolved frame.
            a.texture = msColor;
            a.resolveTexture = color;
            a.storeAction = MTLStoreActionStoreAndMultisampleResolve;
            pass.depthAttachment.texture = msDepth;
            pass.depthAttachment.resolveTexture = depth;
            pass.depthAttachment.storeAction = MTLStoreActionStoreAndMultisampleResolve;
        }
        encoder = [commands renderCommandEncoderWithDescriptor:pass];
    }
}
void draw(const State &s, Primitive primitive, const void *vertices, unsigned vertexCount,
          const uint16_t *indices, unsigned count) {
    @autoreleasepool {
        if (!encoder) clear(false, 0, false, 1);
        [encoder setRenderPipelineState:pipeline(s)];
        auto &d = depthStates[(s.depthTest << 1) | s.depthWrite];
        if (!d) {
            auto desc = [MTLDepthStencilDescriptor new];
            // The depth buffer is reversed, 1 - D3D's: with the near plane at 5 cm D3D's leaves everything far away
            // in the last steps before 1, centimetres apart, where a float next to 0 stays precise.
            auto test = s.depthTest - 1;
            if (test == MTLCompareFunctionLess || test == MTLCompareFunctionLessEqual) test += 3;
            else if (test == MTLCompareFunctionGreater || test == MTLCompareFunctionGreaterEqual) test -= 3;
            desc.depthCompareFunction = MTLCompareFunction(test);
            desc.depthWriteEnabled = s.depthWrite;
            d = [gpu newDepthStencilStateWithDescriptor:desc];
        }
        [encoder setDepthStencilState:d];
        // Projected surfaces (blood, tracks, shadows) and the 4ds decals share their
        // receiver's depth. As Mafia FusionFix does for D3D9 (PostFX.ixx,
        // InitShadowZBias): any D3DRS_ZBIAS draws at 16, each unit 1/(2^20 - 1) of
        // the depth range (exact, in the vertex shader: Metal scales a float buffer's
        // constant bias by the depth's exponent), plus -0.125 per unit of the slope,
        // most of it when looking along the ground at a low angle.
        // The projected surfaces (8 and up) go above the decals (2): at the same bias a
        // shadow over tram tracks ties with them, and rounding, Intel's especially,
        // decides which parts of it show.
        const float bias = s.bias > 2 ? 24.f : s.bias ? 16.f : 0.f;
        Uniforms uniforms = s.uniforms;
        uniforms.depthOffset = bias / float((1 << 20) - 1) / std::max(s.zmax - s.zmin, 1e-6f);
        // The layers are finer: 16 are half a pixel's slope and, for what faces the eye, 16 millionths of the distance.
        if (!uniforms.screen)
            for (int i=2; i<16; i+=4) uniforms.transform[i] *= 1 + s.layer * 1e-6f;
        [encoder setDepthBias:0 slopeScale:0.125f * bias + (uniforms.screen ? 0 : s.layer / 32.f) clamp:0];
        // Clockwise is Metal's default front face. D3DCULL_CCW discards back faces.
        [encoder setCullMode:s.cull == 3 ? MTLCullModeBack : s.cull == 2 ? MTLCullModeFront : MTLCullModeNone];
        [encoder setTriangleFillMode:s.wireframe ? MTLTriangleFillModeLines : MTLTriangleFillModeFill];
        const float *v = s.uniforms.viewport;
        [encoder setViewport:MTLViewport{v[0], v[1], v[2], v[3], 1 - s.zmax, 1 - s.zmin}];
        size_t off;
        auto vb = frame().copy(vertices, vertexCount * s.uniforms.stride * 4, off);
        [encoder setVertexBuffer:vb offset:off atIndex:0];
        [encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
        [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
        for (int i = 0; i < 2; ++i) {
            auto t = (__bridge id<MTLTexture>)s.textures[i];
            [encoder setFragmentTexture:t ?: white atIndex:i];
            [encoder setFragmentSamplerState:sampler(s.samplers[i]) atIndex:i];
        }
        if (s.car) {
            [encoder setFragmentBytes:s.water length:sizeof(*s.water) atIndex:2];
            [encoder setFragmentTexture:(__bridge id<MTLTexture>)s.sky atIndex:2];
        } else if (s.water) {
            [encoder setVertexBytes:s.water length:sizeof(*s.water) atIndex:2];
            [encoder setFragmentBytes:s.water length:sizeof(*s.water) atIndex:1];
            [encoder setFragmentTexture:(__bridge id<MTLTexture>)s.sky atIndex:2];
        }
        if (s.spots) {
            auto normals = frame().copy(s.normals, vertexCount * 3 * sizeof(float), off);
            [encoder setVertexBuffer:normals offset:off atIndex:2];
            [encoder setFragmentBytes:s.spots length:sizeof(*s.spots) atIndex:1];
        }
        constexpr MTLPrimitiveType types[] = { MTLPrimitiveTypePoint, MTLPrimitiveTypeLine,
            MTLPrimitiveTypeLineStrip, MTLPrimitiveTypeTriangle, MTLPrimitiveTypeTriangleStrip };
        if (indices) {
            auto ib = frame().copy(indices, count * sizeof(*indices), off);
            [encoder drawIndexedPrimitives:types[primitive] indexCount:count indexType:MTLIndexTypeUInt16
                               indexBuffer:ib indexBufferOffset:off];
        } else {
            [encoder drawPrimitives:types[primitive] vertexStart:0 vertexCount:count];
        }
    }
}
int sunMapSize() { return TARGET_OS_IPHONE ? 2048 : 4096; }
void sunMap(const SunVertex *vertices, unsigned count, const SunPart *parts, unsigned partCount) {
    @autoreleasepool {
        if (!sunFar) {
            sunFar = makeTexture(sunMapSize(), sunMapSize(), 1, MTLPixelFormatDepth16Unorm,
                                 MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
            for (int i = 0; i < 2; ++i) {
                auto p = [MTLRenderPipelineDescriptor new];
                p.vertexFunction = [shaders newFunctionWithName:@"sunCaster"];
                p.fragmentFunction = i ? [shaders newFunctionWithName:@"sunHoles"] : nil;
                p.depthAttachmentPixelFormat = MTLPixelFormatDepth16Unorm;
                NSError *error = nil;
                sunCasters[i] = [gpu newRenderPipelineStateWithDescriptor:p error:&error];
                if (!sunCasters[i]) throw std::runtime_error(error.localizedDescription.UTF8String);
            }
            auto d = [MTLDepthStencilDescriptor new];
            d.depthCompareFunction = MTLCompareFunctionGreater;  // the nearest to the sun
            d.depthWriteEnabled = YES;
            sunNearest = [gpu newDepthStencilStateWithDescriptor:d];
        }
        begin();
        endPass();
        // Its own buffer, freed with the frame: it's seldom needed
        id<MTLBuffer> buffer = count ? [gpu newBufferWithBytes:vertices length:count * sizeof(*vertices)
                                                       options:MTLResourceStorageModeShared] : nil;
        if (count && !buffer) throw std::bad_alloc();
        auto pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.depthAttachment.texture = sunFar;
        pass.depthAttachment.loadAction = MTLLoadActionClear;
        pass.depthAttachment.clearDepth = 0;
        pass.depthAttachment.storeAction = MTLStoreActionStore;
        auto e = [commands renderCommandEncoderWithDescriptor:pass];
        [e setDepthStencilState:sunNearest];
        [e setDepthClipMode:MTLDepthClipModeClamp];
        [e setVertexBuffer:buffer offset:0 atIndex:0];
        for (unsigned i = 0; i < partCount; ++i) {
            [e setRenderPipelineState:sunCasters[parts[i].texture ? 1 : 0]];
            if (parts[i].texture) [e setFragmentTexture:(__bridge id<MTLTexture>)parts[i].texture atIndex:0];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:parts[i].first vertexCount:parts[i].count];
        }
        [e endEncoding];
    }
}
void sunRays(const Sun &s) {
    @autoreleasepool {
        if (!sunShade) {
            const auto use = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            sunShade = makeTexture(width(), height(), 1, MTLPixelFormatRG16Float, use);
            sunBeam = makeTexture((width() + 3) / 4, (height() + 3) / 4, 1, format, use);
        }
        if (!sunPasses[0]) {
            NSString *const names[] = {@"sunShadows", @"sunBeams", @"sunLight"};
            for (int i = 0; i < 3; ++i) {
                auto p = [MTLRenderPipelineDescriptor new];
                p.vertexFunction = [shaders newFunctionWithName:@"fullscreen"];
                p.fragmentFunction = [shaders newFunctionWithName:names[i]];
                auto a = p.colorAttachments[0];
                a.pixelFormat = i ? format : MTLPixelFormatRG16Float;
                if (i == 2) {
                    p.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
                    p.rasterSampleCount = samples;
                    a.blendingEnabled = YES;
                    a.sourceRGBBlendFactor = MTLBlendFactorOne;
                    a.destinationRGBBlendFactor = MTLBlendFactorSourceAlpha;
                    a.sourceAlphaBlendFactor = MTLBlendFactorZero;
                    a.destinationAlphaBlendFactor = MTLBlendFactorOne;
                }
                NSError *error = nil;
                sunPasses[i] = [gpu newRenderPipelineStateWithDescriptor:p error:&error];
                if (!sunPasses[i]) throw std::runtime_error(error.localizedDescription.UTF8String);
            }
        }
        begin();
        endPass();  // resolves the picture and its depth
        id<MTLTexture> targets[] = {sunShade, sunBeam};
        for (int i = 0; i < 2; ++i) {
            auto pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = targets[i];
            pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
            auto e = [commands renderCommandEncoderWithDescriptor:pass];
            [e setRenderPipelineState:sunPasses[i]];
            [e setFragmentBytes:&s length:sizeof(s) atIndex:0];
            const float size[] = {float(targets[i].width), float(targets[i].height)};
            [e setFragmentBytes:size length:sizeof(size) atIndex:1];
            [e setFragmentTexture:depth atIndex:0];
            [e setFragmentTexture:color atIndex:1];
            [e setFragmentTexture:sunFar ?: depth atIndex:2];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [e endEncoding];
        }
        // The last goes on in the frame's own pass, which the HUD is drawn in too. The frame's depth can't be read
        // there: the distances come with the shadows.
        clear(false, 0, false, 1);
        [encoder setRenderPipelineState:sunPasses[2]];
        [encoder setCullMode:MTLCullModeNone];
        [encoder setTriangleFillMode:MTLTriangleFillModeFill];
        [encoder setViewport:MTLViewport{0, 0, double(width()), double(height()), 0, 1}];
        [encoder setFragmentBytes:&s length:sizeof(s) atIndex:0];
        [encoder setFragmentTexture:sunShade atIndex:0];
        [encoder setFragmentTexture:sunBeam atIndex:1];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    }
}
// A submitted frame can spend multiple refresh periods waiting for display.
// Measure actual presentation separately from game-loop throughput.
static void displayTiming(double timestamp) {
    static std::mutex mutex;
    std::lock_guard<std::mutex> guard(mutex);
    static double first, last, worst;
    static unsigned count, dropped;
    if (timestamp <= 0) {
        if (++dropped % 120 == 0) fprintf(stderr, "Display: %u frames without a timestamp\n", dropped);
        return;
    }
    if (!first) { first = last = timestamp; return; }
    if (timestamp <= last) return;
    worst = std::max(worst, timestamp - last);
    last = timestamp;
    if (++count < 120) return;
    fprintf(stderr, "Display: %.1f fps, longest interval %.2f ms, %u discarded\n",
        count / (last - first), worst * 1000, dropped);
    first = last;
    count = dropped = 0;
    worst = 0;
}

#if TARGET_OS_IPHONE
// The touch controls' texture for this frame, redrawn only when they changed; nil when they're hidden
id<MTLTexture> overlayTexture() {
    if (!overlayPipeline || !sdlWindow || !mafia::touchOverlay()) { overlayCurrent = -1; return nil; }
    int w = 0, h = 0;
    SDL_GetWindowSize(sdlWindow, &w, &h);
    if (w <= 0 || h <= 0) return nil;
    const float scale = 2;  // pixels per point: sharp enough, and a quarter of a 3x screen to draw and upload
    const int pw = int(w * scale), ph = int(h * scale);
    id<MTLTexture> last = overlayCurrent >= 0 ? overlays[overlayCurrent] : nil;
    const bool sized = overlayPixels.size() == size_t(pw) * ph * 4;
    if (last && sized && !mafia::touch::changed()) return last;
    SDL_Rect safe{0, 0, w, h};
    SDL_GetWindowSafeArea(sdlWindow, &safe);
    const CGRect inside = CGRectMake(safe.x, safe.y, safe.w, safe.h);
    auto parts = mafia::touch::damage(w, h, inside);
    if (!sized) {
        overlayPixels.assign(size_t(pw) * ph * 4, 0);
        parts.assign(1, CGRectMake(0, 0, w, h));
        for (auto &t : overlays) t = nil;
    }
    if (last && parts.empty()) return last;
    auto pixels = [&](int x, int y) { return overlayPixels.data() + (size_t(y) * pw + x) * 4; };
    for (const CGRect &r : parts) {
        const int x = int(r.origin.x * scale), y = int(r.origin.y * scale);
        const int rw = int(r.size.width * scale), rh = int(r.size.height * scale);
        for (int row = 0; row < rh; ++row) memset(pixels(x, y + row), 0, size_t(rw) * 4);
    }
    if (!parts.empty()) {
        static CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef ctx = CGBitmapContextCreate(overlayPixels.data(), pw, ph, 8, pw * 4, space,
                                                 kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
        if (!ctx) return nil;
        // Points, y down
        CGContextTranslateCTM(ctx, 0, ph);
        CGContextScaleCTM(ctx, scale, -scale);
        CGContextClipToRects(ctx, parts.data(), parts.size());
        mafia::touch::draw(ctx, w, h, inside, false);
        CGContextRelease(ctx);
    }
    // Each of the textures misses what was drawn since its own last turn
    for (auto &s : overlayStale) s.insert(s.end(), parts.begin(), parts.end());
    overlayCurrent = (overlayCurrent + 1) % 3;
    __strong id<MTLTexture> &t = overlays[overlayCurrent];
    auto &stale = overlayStale[overlayCurrent];
    if (!t) {
        t = makeTexture(pw, ph, 1, format, MTLTextureUsageShaderRead);
        stale.assign(1, CGRectMake(0, 0, w, h));
    }
    for (const CGRect &r : stale) {
        const int x = int(r.origin.x * scale), y = int(r.origin.y * scale);
        const int rw = int(r.size.width * scale), rh = int(r.size.height * scale);
        if (rw > 0 && rh > 0)
            [t replaceRegion:MTLRegionMake2D(x, y, rw, rh) mipmapLevel:0 withBytes:pixels(x, y) bytesPerRow:pw * 4];
    }
    stale.clear();
    return t;
}
#endif
void present() {
    @autoreleasepool {
        endPass();
        waitForeground();
        if (layer) {
            auto drawable = [layer nextDrawable];
            if (drawable) {
                begin();
                auto pass = [MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture = drawable.texture;
                pass.colorAttachments[0].loadAction = MTLLoadActionClear;
                pass.colorAttachments[0].storeAction = MTLStoreActionStore;
                pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
                auto out = [commands renderCommandEncoderWithDescriptor:pass];
                double w = drawable.texture.width, h = drawable.texture.height;
                double scale = std::min(w / width(), h / height());
                double sx = width()*scale, sy = height()*scale;
                [out setViewport:MTLViewport{(w-sx)/2, (h-sy)/2, sx, sy, 0, 1}];
                [out setRenderPipelineState:blit];
                [out setFragmentTexture:color atIndex:0];
                [out setFragmentBytes:curve length:sizeof(curve) atIndex:0];
                [out drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
#if TARGET_OS_IPHONE
                if (id<MTLTexture> controls = overlayTexture()) {
                    // The whole screen, not the game's letterboxed picture
                    [out setViewport:MTLViewport{0, 0, w, h, 0, 1}];
                    [out setRenderPipelineState:overlayPipeline];
                    [out setFragmentTexture:controls atIndex:0];
                    [out drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                }
#endif
                [out endEncoding];
#if !TARGET_OS_SIMULATOR  // the Simulator's drawables report no presentation
                if (measurePresentation)
                    [drawable addPresentedHandler:^(id<MTLDrawable> d) { displayTiming(d.presentedTime); }];
#if TARGET_OS_IPHONE
                if (mafia::ios::onAirPlay())
                    [drawable addPresentedHandler:^(id<MTLDrawable> d) { mafia::ios::presented(d.presentedTime); }];
#endif
#endif
                [commands presentDrawable:drawable];
            }
        }
        submit();
    }
}
void readback(void *bgra) {
    sync();
    [color getBytes:bgra bytesPerRow:width()*4 fromRegion:MTLRegionMake2D(0, 0, width(), height()) mipmapLevel:0];
}
void readDepth(uint16_t *dst) {
    @autoreleasepool {
        endPass();
        begin();
        size_t pitch = (width()*4 + 255) & ~size_t(255);
        auto data = [gpu newBufferWithLength:pitch*height() options:MTLResourceStorageModeShared];
        auto copy = [commands blitCommandEncoder];
        [copy copyFromTexture:depth sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(width(), height(), 1) toBuffer:data destinationOffset:0
       destinationBytesPerRow:pitch destinationBytesPerImage:pitch*height()];
        [copy endEncoding];
        sync();
        auto p = static_cast<const float *>(data.contents);
        for (int y = 0; y < height(); ++y)
            for (int x = 0; x < width(); ++x)
                *dst++ = uint16_t(std::clamp(1 - p[y*pitch/4+x], 0.f, 1.f) * 65535.f);
    }
}
bool capture(const char *path) {
    @autoreleasepool {
        std::vector<uint32_t> pixels(width() * height());
        readback(pixels.data());
        auto space = CGColorSpaceCreateDeviceRGB();
        auto ctx = CGBitmapContextCreate(pixels.data(), width(), height(), 8, width()*4, space,
            uint32_t(kCGBitmapByteOrder32Little) | uint32_t(kCGImageAlphaNoneSkipFirst));
        CGColorSpaceRelease(space);
        if (!ctx) return false;
        auto img = CGBitmapContextCreateImage(ctx);
        auto url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        auto file = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.png"), 1, nullptr);
        bool success = false;
        if (file) {
            CGImageDestinationAddImage(file, img, nullptr);
            success = CGImageDestinationFinalize(file);
            CFRelease(file);
        }
        CGImageRelease(img);
        CGContextRelease(ctx);
        return success;
    }
}
}
